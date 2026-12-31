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
 */
#include "oled_canvas.h"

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
    for (int i = 0; i < 6; i++) {
        if (((seed + (uint32_t)i) & 1u) == 0u) kso_px(c, x - 3 - i * 2, y, true);
    }
    kso_hline(c, x - 20 - (int)(seed % 4u), y + (int)((seed >> 3) & 1u), 2, true);
}

/* Ten streaks fly right at per-streak speeds and wrap inside a band wider than
   the panel, so a streak enters from the left edge instead of popping in. */
static void streaks(kso_canvas_t *c, uint32_t t, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 19u);
        int len = 5 + (int)((h >> 5) % 16u);
        int y = 8 + (int)((h >> 11) % 88u);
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
        kso_px(c, x, y, true);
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
    int x = (int)((t / 11u) % (uint32_t)KSO_WIDTH);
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
        if (lit > 0) kso_fill_rect(c, x, 122 - lit, 5, lit, true);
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
