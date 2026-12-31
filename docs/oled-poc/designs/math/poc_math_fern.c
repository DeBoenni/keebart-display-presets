// Animation: always
/*
 * PoC 923 — "Math Fern" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A Barnsley fern grown by an iterated
 * function system in Q8.8 fixed point (scale 256): four affine maps chosen
 * per step by a Park-Miller LCG (Schrage's split keeps the 16807 multiply
 * inside int32), re-run from a fixed seed every frame up to
 * step = (now_ms/4) % 4000, so each frame is a pure function of now_ms.
 *
 * Left:  full fern as dots, x in [-2.2, 2.7], y in [0, 10]; a small
 *        rectangle marks the window the right half zooms into, plus a
 *        STEP iteration counter at the bottom.
 * Right: fixed zoom window on the lower-left frond, x in [-2.3, -0.1],
 *        y in [1.2, 5.2], with a centre reticle and an "IFS 4000" label.
 */
#include "oled_canvas.h"

#define FERN_SEED  987654321u   /* LCG seed constant: fixed -> deterministic */
#define FERN_STEPS 4000u
#define SKIP       20u          /* transient iterations are not plotted */
#define FIELD_X0   2            /* plot field: x 2..61, y 12..115 */
#define FIELD_W    60
#define FIELD_BOT  115
#define FIELD_H    103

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

/* Iterate the IFS from (0,0) up to `step`, plotting every point past the
   transient. Window: x in [xmin, xmin+xrange], y in [ymin, ymax], Q8.8. */
static void plot_fern(kso_canvas_t *c, uint32_t step,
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
        kso_px(c, px, py, true);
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
    uint32_t step = (s->now_ms / 4u) % FERN_STEPS;
    kso_draw_text_centered(c, 32, 2, "FERN", true);
    kso_rect(c, 1, 11, 62, 105, true);
    plot_fern(c, step, -563, 1254, 0, 2560);     /* x [-2.2,2.7], y [0,10] */
    /* outline of the right half's zoom window, mapped into this field */
    kso_rect(c, 2, 62, 26, 42, true);
    kso_draw_text(c, 2, 118, "STEP", true);
    draw_num(c, 30, 118, step);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = (s->now_ms / 4u) % FERN_STEPS;
    kso_draw_text_centered(c, 32, 2, "ZOOM", true);
    kso_rect(c, 1, 11, 62, 105, true);
    plot_fern(c, step, -589, 563, 307, 1331);   /* x [-2.3,-0.1], y [1.2,5.2] */
    kso_vline(c, 32, 60, 7, true);              /* zoom-centre reticle */
    kso_hline(c, 29, 63, 7, true);
    kso_draw_text_centered(c, 32, 118, "IFS 4000", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
