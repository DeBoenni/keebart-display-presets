// Animation: always
/*
 * PoC 923 — "Math Fern" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A Barnsley fern grown by an iterated
 * function system in Q8.8 fixed point (scale 256): four affine maps chosen
 * per step by a Park-Miller LCG (Schrage's split keeps the 16807 multiply
 * inside int32), re-run from a fixed seed every frame, so each frame is a
 * pure function of now_ms.
 *
 * Left:  full fern as dots, x in [-2.2, 2.7], y in [0, 10]; a small
 *        rectangle marks the window the right half zooms into, plus a
 *        STEP iteration counter at the bottom.
 * Right: fixed zoom window on the lower-left frond, x in [-2.3, -0.1],
 *        y in [1.2, 5.2], with a centre reticle and an "IFS 4000" label.
 *
 * Motion: the 17 s cycle is choreographed instead of a linear sawtooth —
 *   the fern grows with ease-in-out over 15000 ms (slow start, fast middle,
 *   gentle settle), holds the full figure for 1000 ms (hold discipline),
 *   then fades out through the Bayer matrix with ease-in over 1000 ms
 *   before regrowing. The newest ~100 points draw as fat dots that settle
 *   to single pixels as they age (follow-through landing trail). 
 *   ANTICIPATION: during the last 100 ms of the hold the zoom rectangle
 *   insets 1 px (counter-move before the fade). SUPPORT: the STEP label and
 *   counter re-reveal staggered 100 ms apart at cycle start, and the
 *   counter lags 100 ms behind the growth front. TEXTURE: the right-half
 *   reticle breathes through the Bayer matrix on a 6.4 s loop. The IFS
 *   curves themselves are organic arcs by construction. All beats
 *   quantized to 100 ms.
 */
#include "oled_canvas.h"

#define FERN_SEED  987654321u   /* LCG seed constant: fixed -> deterministic */
#define FERN_STEPS 4000u
#define SKIP       20u          /* transient iterations are not plotted */
#define GROW_MS    15000u       /* eased growth phase */
#define HOLD_MS    1000u        /* full-figure hold */
#define FADE_MS    1000u        /* Bayer fade-out before regrow */
#define CYCLE_MS   (GROW_MS + HOLD_MS + FADE_MS)   /* 17000 ms */
#define FADE_START (GROW_MS + HOLD_MS)
#define FIELD_X0   2            /* plot field: x 2..61, y 12..115 */
#define FIELD_W    60
#define FIELD_BOT  115
#define FIELD_H    103

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Barnsley fern maps in Q8.8: x' = (a*x + b*y + e*256) >> 8, same for y'. */
static const int16_t MAP_A[4] = {   0, 218,  51, -38 };  /* 0.85, 0.20, -0.15 */
static const int16_t MAP_B[4] = {   0,  10, -67,  72 };  /* 0.04, -0.26, 0.28 */
static const int16_t MAP_C[4] = {   0, -10,  59,  67 };  /* -0.04, 0.23, 0.26 */
static const int16_t MAP_D[4] = {  41, 218,  56,  61 };  /* 0.16, 0.85, 0.22, 0.24 */
static const int16_t MAP_E[4] = {   0,   0,   0,   0 };
static const int16_t MAP_F[4] = {   0, 410, 410, 113 };  /* 1.6, 1.6, 0.44 */

/* Park-Miller MINSTD (x = 16807*x mod 2^31-1) via Schrage: all int32. */
static uint32_t lcg_next(uint32_t *seed) {
    uint32_t s = *seed;
    int32_t hi = (int32_t)(s / 127773u);
    int32_t lo = (int32_t)(s % 127773u);
    int32_t v = 16807 * lo - 2836 * hi;
    if (v <= 0) v += 2147483647;
    *seed = (uint32_t)v;
    return (uint32_t)v;
}

/* Eased growth: iteration count at cycle time cyc (ease-in-out over
 * GROW_MS, full figure during the hold). */
static uint32_t step_at(uint32_t cyc) {
    if (cyc >= GROW_MS) return FERN_STEPS;
    int prog = (int)(cyc * 256u / GROW_MS);
    return (uint32_t)((FERN_STEPS * (uint32_t)ease_in_out(prog)) / 256u);
}

/* Cycle fade level: ease-out materialize over the first 200 ms, ease-in
 * Bayer fade-out over the last FADE_MS. */
static int fade_at(uint32_t cyc) {
    if (cyc >= FADE_START) {
        int prog = (int)((cyc - FADE_START) * 256u / FADE_MS);
        return 16 - (ease_in(prog) * 16) / 256;
    }
    if (cyc < 200u) return (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    return 16;
}

/* Iterate the IFS from (0,0) up to `step`, plotting every point past the
   transient. Window: x in [xmin, xmin+xrange], y in [ymin, ymax], Q8.8.
   The newest ~100 points draw as fat dots that settle to pixels as they
   age (follow-through); `fade` dithers the whole figure through Bayer. */
static void plot_fern(kso_canvas_t *c, uint32_t step, int fade,
                      int xmin, int xrange, int ymin, int ymax) {
    if (xrange <= 0 || ymax <= ymin) return;
    uint32_t seed = FERN_SEED;
    int x = 0, y = 0;
    for (uint32_t i = 0u; i < step; i++) {
        uint32_t r = lcg_next(&seed);
        int p = (int)(r % 100u);
        int m = p == 0 ? 0 : (p <= 85 ? 1 : (p <= 92 ? 2 : 3)); /* 1/85/7/7 % */
        int nx = (MAP_A[m] * x + MAP_B[m] * y + (MAP_E[m] << 8)) >> 8;
        int ny = (MAP_C[m] * x + MAP_D[m] * y + (MAP_F[m] << 8)) >> 8;
        x = nx;
        y = ny;
        if (i < SKIP) continue;
        int px = FIELD_X0 + (x - xmin) * FIELD_W / xrange;
        int py = FIELD_BOT - (y - ymin) * FIELD_H / (ymax - ymin);
        if (fade >= 16) {
            if (i + 100u >= step) kso_fill_circle(c, px, py, 1, true);
            else kso_px(c, px, py, true);
        } else {
            px_fade(c, px, py, fade);
        }
    }
}

/* Plain decimal uint32, no padding. */
static void draw_num(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    uint32_t step = step_at(cyc);
    int fade = fade_at(cyc);

    kso_draw_text_centered(c, 32, 2, "FERN", true);
    kso_rect(c, 1, 11, 62, 105, true);
    plot_fern(c, step, fade, -563, 1254, 0, 2560);   /* x [-2.2,2.7], y [0,10] */

    /* outline of the right half's zoom window, mapped into this field.
     * Anticipation: insets 1 px during the last 100 ms of the hold, before
     * the fade-out begins. */
    int inset = (cyc >= FADE_START - 100u && cyc < FADE_START) ? 1 : 0;
    kso_rect(c, 2 + inset, 62 + inset, 26 - 2 * inset, 42 - 2 * inset, true);

    /* SUPPORT readouts re-reveal staggered 100 ms apart at cycle start;
     * the counter lags 100 ms behind the growth front (follow-through) */
    if (cyc >= 100u) kso_draw_text(c, 2, 118, "STEP", true);
    if (cyc >= 200u) draw_num(c, 30, 118, step_at(cyc > 100u ? cyc - 100u : 0u));
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    uint32_t step = step_at(cyc);
    int fade = fade_at(cyc);

    kso_draw_text_centered(c, 32, 2, "ZOOM", true);
    kso_rect(c, 1, 11, 62, 105, true);
    plot_fern(c, step, fade, -589, 563, 307, 1331); /* x [-2.3,-0.1], y [1.2,5.2] */

    /* TEXTURE: zoom-centre reticle breathing through the Bayer matrix */
    int rlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;   /* 6..14 */
    for (int y = 60; y < 67; y++) px_fade(c, 32, y, rlevel);
    for (int x = 29; x < 36; x++) px_fade(c, x, 63, rlevel);

    if (cyc >= 100u) kso_draw_text_centered(c, 32, 118, "IFS 4000", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
