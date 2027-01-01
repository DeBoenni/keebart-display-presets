// Animation: always
/*
 * PoC 6 — "Campfire" (OLED 64x128, Sofle Choc Pro).
 *
 * Cozy campfire at night, fully deterministic from now_ms. Flames flicker at
 * full frame rate, so "always" mode is used: at balanced mode's 2 fps idle
 * throttle the flame would strobe instead of dancing.
 *
 * Typing stokes the fire: wpm grows the flame height and a key press within
 * the last ~700 ms adds a visible flare-up (last_press_ms).
 *
 * Left:  wide scene — crescent moon, twinkling stars, crossed logs, flickering
 *         flame, rising embers, "CAMPFIRE" / "COZY NIGHT" labels.
 * Right: close-up of the fire with a bigger flame + more embers, plus a
 *         "HEAT" bar and WPM readout driven by typing speed.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the press flare decays on an ease_out curve (fast attack,
 *     gentle 700ms tail) instead of a linear ramp; flame flicker is a
 *     per-frame deterministic hash plus a slow swell — fire flickers
 *     irregularly, not on a metronome.
 *   Layers: HERO = the flame + press flare; SUPPORT = embers, which now
 *     Bayer-fade as they climb (follow-through: they dissolve instead of
 *     blinking out) on 100ms-quantized rise times; TEXTURE = stars, now
 *     Bayer-dithered twinkles staggered 400ms per index.
 *   Restraint: the HEAT bar is telemetry and stays linear.
 *   Timing: all periods quantized to 100ms (flare 700ms, ember rises
 *     2000..3900ms, star periods = index * 100ms).
 */
#include "oled_canvas.h"

#define EMBER_COUNT 12

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* Twinkling stars in the sky band (y <= 36, clear of the flame).
 * TEXTURE: each star twinkles through the Bayer matrix as a density fade on
 * a 100ms-quantized period, staggered 400ms per index. */
static void stars(kso_canvas_t *c, uint32_t now) {
    static const uint8_t ST[8][3] = {
        {4, 10, 23}, {12, 20, 31}, {20, 14, 19}, {26, 30, 37},
        {44, 36, 21}, {52, 26, 29}, {58, 8, 17}, {8, 34, 27},
    };
    for (unsigned i = 0; i < 8u; i++) {
        uint32_t period = (uint32_t)ST[i][2] * 100u;          /* quantized */
        uint32_t ph = ((now + i * 400u) % period) * 32u / period;
        int level = ph < 16u ? (int)ph : 32 - (int)ph;         /* 0..16..0 */
        if (bayer_on(ST[i][0], ST[i][1], level)) kso_px(c, ST[i][0], ST[i][1], true);
        if (level >= 12) {
            if (bayer_on(ST[i][0] - 1, ST[i][1], level)) kso_px(c, ST[i][0] - 1, ST[i][1], true);
            if (bayer_on(ST[i][0] + 1, ST[i][1], level)) kso_px(c, ST[i][0] + 1, ST[i][1], true);
        }
    }
}

/* Flickering flame: filled teardrop with a hollow core and a swaying tip.
 * boost (from wpm / recent keypress) grows the flame height. Flicker is a
 * per-frame deterministic hash plus a slow 2000ms swell. */
static void flame(kso_canvas_t *c, int cx, int base_y, uint32_t now, int boost) {
    uint32_t fr = now / 100u;
    int flick = (int)((fr * 2654435761u) >> 24) % 7 - 3;       /* -3..3 */
    int h = 16 + boost + flick + kso_sin32(now / 2000u) * 3 / 127;
    if (h < 8) h = 8;
    if (h > 40) h = 40;
    for (int i = 0; i < h; i++) {
        int half = (h - i) * 5 / h + 1;
        int sway = (kso_sin32(now / 100u + (uint32_t)i * 2u + 5u) * (i + 6)) / (h * 24);
        int xc = cx + sway;
        kso_hline(c, xc - half, base_y - i, 2 * half + 1, true);
    }
    /* hollow core reads as the bright inner flame on a 1-bit display */
    for (int i = 3; i < h - 2; i++) {
        int half = (h - i) * 5 / h + 1;
        int sway = (kso_sin32(now / 100u + (uint32_t)i * 2u + 5u) * (i + 6)) / (h * 24);
        int xc = cx + sway;
        int core = half * 2 / 3;
        if (core > 0) kso_hline(c, xc - core, base_y - i, 2 * core + 1, false);
    }
    /* solid glowing base */
    kso_fill_rect(c, cx - 2, base_y - 4, 5, 5, true);
}

/* Embers rising from the flame, wobbling sideways. SUPPORT layer: rise times
 * are quantized to 100ms and each ember Bayer-fades as it climbs
 * (follow-through: it dissolves instead of blinking out near the top). */
static void embers(kso_canvas_t *c, int cx, int base_y, uint32_t now, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 31u;
        int x0 = cx - 7 + (int)(n % 15u);
        int rise = 34 + (int)((n >> 4) % 26u);
        uint32_t dur = 2000u + ((n >> 8) % 20u) * 100u;   /* 2000..3900ms */
        uint32_t prog = ((now + (n >> 12) * 300u) % dur) * (uint32_t)rise / dur;
        int y = base_y - 6 - (int)prog;
        int x = x0 + (kso_sin32(now / 200u + (uint32_t)i * 9u) * 3) / 127;
        int level = (rise - (int)prog) * 16 / rise;       /* 16 -> 0 climbing */
        if (level < 2) level = 2;
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
        if (prog < 6u && bayer_on(x + 1, y, level)) {
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
        }
    }
}

/* Crossed logs + end caps + a few stones. */
static void logs(kso_canvas_t *c, int cx, int gy) {
    kso_line(c, cx - 10, gy - 2, cx + 10, gy + 1, true);
    kso_line(c, cx - 10, gy - 1, cx + 10, gy + 2, true);
    kso_line(c, cx - 10, gy + 1, cx + 10, gy - 2, true);
    kso_line(c, cx - 10, gy + 2, cx + 10, gy - 1, true);
    kso_fill_circle(c, cx - 10, gy, 2, true);
    kso_fill_circle(c, cx + 10, gy, 2, true);
    kso_px(c, cx - 14, gy + 3, true);
    kso_px(c, cx + 14, gy + 2, true);
    kso_px(c, cx + 12, gy + 4, true);
    kso_px(c, cx - 13, gy + 4, true);
}

/* Recent keypresses flare the fire up for 700 ms; the flare decays on an
 * ease_out curve (fast attack, gentle tail) instead of a linear ramp. */
static int stoke_boost(const kso_state_t *s) {
    uint32_t idle = s->now_ms >= s->last_press_ms ? s->now_ms - s->last_press_ms : 0u;
    if (idle >= 700u) return 0;
    int p = (int)(idle * 256u / 700u);
    return 7 * (256 - ease_out(p)) / 256;      /* 7 -> 0, eased */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_draw_text_centered(c, 32, 2, "CAMPFIRE", true);
    /* crescent moon */
    kso_fill_circle(c, 54, 15, 5, true);
    kso_fill_circle(c, 56, 14, 4, false);
    stars(c, now);
    int ground = 118;
    kso_hline(c, 0, ground, 64, true);
    logs(c, 32, ground - 3);
    int boost = (int)s->wpm / 14 + stoke_boost(s);
    flame(c, 32, ground - 4, now, boost);
    embers(c, 32, ground - 4, now, EMBER_COUNT);
    kso_draw_text_centered(c, 32, 120, "COZY NIGHT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    stars(c, now + 900u);
    kso_draw_text_centered(c, 32, 2, "STOKE", true);
    int ground = 97;
    kso_hline(c, 0, ground, 64, true);
    logs(c, 32, ground - 3);
    int wpm = s->wpm > 100u ? 100 : (int)s->wpm;
    int boost = 6 + wpm / 8 + stoke_boost(s);
    flame(c, 32, ground - 4, now, boost);
    embers(c, 32, ground - 4, now, EMBER_COUNT + 4);
    /* telemetry: heat bar follows wpm (linear on purpose) */
    kso_hline(c, 0, 104, 64, true);
    kso_draw_text(c, 2, 109, "HEAT", true);
    char n[4] = {
        (char)('0' + (unsigned)wpm / 100u % 10u),
        (char)('0' + (unsigned)wpm / 10u % 10u),
        (char)('0' + (unsigned)wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 30, 109, n, true);
    kso_draw_text(c, 48, 109, "WPM", true);
    kso_rect(c, 2, 119, 60, 8, true);
    int w = wpm * 56 / 100;
    if (w > 0) kso_fill_rect(c, 3, 120, w, 6, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
