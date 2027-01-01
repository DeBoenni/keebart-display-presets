// Animation: always
/*
 * PoC 304 — "Wind Streaks" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. The left half is open air, the right half is
 * a dune field measured by a speed ladder. Every streak carries a hashed phase,
 * length and period, so one state snapshot plus one clock value always paint
 * one frame and nothing is remembered between frames. wpm only shortens the
 * periods: it changes how fast the air moves, never where anything sits.
 *
 * Left:  ten streaks with trails and dust behind them, drifting motes, leaning
 *        grass at the foot of the panel.
 * Right: four scrolling dune contours, a gust marker on the top ridge, and an
 *        eight-bar speed ladder on one baseline.
 *
 * Motion: the wind drift, dune scroll and grass sway are continuous loops
 *         and stay linear per spec (the sanctioned use of linear). HERO =
 *         streaks with Bayer-dithered ghost trails; SUPPORT = gust marker
 *         (sine glide, eased at both edges, instead of a linear wrap) and
 *         the speed ladder (dithered crests); TEXTURE = motes (dithered
 *         twinkle) and grass. Streaks ride a slight perpendicular sine bob
 *         (arc layer). All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ghost trails, twinkle and ladder crests fade via 4x4 Bayer ordered
 * dithering; the gust marker glides on a sine. Continuous loops (drift,
 * scroll, sway) stay linear per spec. All durations are multiples of 100 ms.
 */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define STREAKS 10
#define MOTES 14

/* One avalanche mix: each streak, mote and blade owns a seed from its index. */
static uint32_t hash32(uint32_t v) {
    v ^= v >> 16;
    v *= 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return v;
}

/* One streak: a solid body, a dotted trail behind it and a single dust dash
   further back, so a wind line reads as a body moving, not as a dash. */
static void streak(kso_canvas_t *c, int x, int y, int len, uint32_t seed) {
    for (int i = 0; i < len; i++) kso_px(c, x + i, y, true);
    /* ghost trail: Bayer-dithered density falls off behind the body instead
     * of binary dotted dashes */
    for (int i = 0; i < 8; i++) {
        if (dither_on(x - 1 - i, y, 16 - i * 2)) kso_px(c, x - 1 - i, y, true);
    }
    kso_hline(c, x - 20 - (int)(seed % 4u), y + (int)((seed >> 3) & 1u), 2, true);
}

/* Ten streaks fly right at per-streak speeds and wrap inside a band wider than
   the panel, so a streak enters from the left edge instead of popping in. */
static void streaks(kso_canvas_t *c, uint32_t t, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 19u);
        int len = 5 + (int)((h >> 5) % 16u);
        /* slight perpendicular sine bob: streaks ride an arc, not a rail */
        int y = 8 + (int)((h >> 11) % 88u) +
                (kso_sin32(t / 90u + (uint32_t)i * 5u) * 2) / 127;
        uint32_t per = 6u + (h >> 23) % 7u;
        int x = (int)((t / per + h % 88u) % ((uint32_t)KSO_WIDTH + 40u)) - 40;
        streak(c, x, y, len, h);
    }
}

/* Drifting motes: hashed dots riding the same wind and bobbing on a fast sine. */
static void motes(kso_canvas_t *c, uint32_t t) {
    for (int i = 0; i < MOTES; i++) {
        uint32_t h = hash32((uint32_t)i * 40503u + 71u);
        int x = (int)((t / (7u + (h >> 28) * 3u) + h % 62u) % (uint32_t)KSO_WIDTH);
        int y = 6 + (int)((h >> 9) % 100u) + kso_sin32(t / 3u + (uint32_t)i) / 32;
        /* twinkle: dithered density breathes on a slow sine */
        int op = 8 + (kso_sin32(t / 70u + (uint32_t)i * 3u) + 127) * 8 / 254;
        if (dither_on(x, y, op)) kso_px(c, x, y, true);
    }
}

/* Leaning grass: each blade bends right from its root and the whole meadow sways
   on one slow sine, so the wind is visible below the streaks as well. */
static void grass(kso_canvas_t *c, uint32_t t) {
    for (int i = 0; i < 12; i++) {
        uint32_t h = hash32((uint32_t)i * 7919u + 5u);
        int root = 2 + (int)(h % 60u);
        int tall = 5 + (int)((h >> 8) % 8u);
        int bend = 1 + (kso_sin32(t / 6u + (uint32_t)i * 3u) + 127) * 3 / 254;
        for (int k = 0; k < tall; k++) {
            int lean = (k * bend) / tall + (int)((h >> 16) & 1u);
            kso_px(c, root + lean, 126 - k, true);
        }
    }
}

/* One dune contour: a travelling sine across the full width. Contours that get
   the doubled phase slide twice as fast as their neighbours. */
static void dune(kso_canvas_t *c, int base_y, int amp, uint32_t phase) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = base_y + kso_sin32(phase + (uint32_t)x * 2u) * amp / 127;
        kso_px(c, x, y, true);
    }
}

/* Gust marker: a caret that rides the top ridge. The ridge sine is evaluated at
   the marker column, so the caret sits on the crest instead of floating. */
static void gust_marker(kso_canvas_t *c, uint32_t t, uint32_t phase, int base_y, int amp) {
    /* the caret glides on a sine (eased at both edges) instead of wrapping
     * linearly across the panel */
    int x = (kso_sin32(t / 90u) + 127) * ((int)KSO_WIDTH - 1) / 254;
    int y = base_y + kso_sin32(phase + (uint32_t)x * 2u) * amp / 127;
    kso_px(c, x, y - 2, true);
    kso_px(c, x - 1, y - 1, true);
    kso_px(c, x + 1, y - 1, true);
    kso_px(c, x, y, true);
    kso_hline(c, x - 6, y - 2, 3, true);
}

/* Speed ladder: eight bars on one baseline, taller to the right, each filled up
   to the reported speed so the same columns read as level and as scale. */
static void ladder(kso_canvas_t *c, uint32_t wpm) {
    int level = (int)(wpm > 120u ? 120u : wpm);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 8;
        int hmax = 6 + i * 3;
        int lit = hmax * level / 120;
        kso_hline(c, x, 122, 5, true);
        if (lit > 0) {
            kso_fill_rect(c, x, 122 - lit, 5, lit, true);
            /* soft dithered crest so the bar melts into the air */
            for (int i = 0; i < 5; i++) {
                if (dither_on(x + i, 122 - lit - 1, 8)) kso_px(c, x + i, 122 - lit - 1, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    /* Typing shortens the phase clock by up to 60 %: the scaled value only ever
       subtracts, so it cannot overflow, and no period can reach zero. */
    uint32_t t = s->now_ms - (s->now_ms / 200u) * fast;
    grass(c, t);
    streaks(c, t, STREAKS);
    motes(c, t);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t slow = s->now_ms / 9u;
    uint32_t fast = slow * 2u;

    dune(c, 14, 6, slow);
    dune(c, 38, 5, fast);
    dune(c, 62, 6, slow + 7u);
    dune(c, 86, 5, fast + 11u);
    gust_marker(c, s->now_ms, slow, 14, 6);
    ladder(c, (uint32_t)s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
