// Animation: always
/*
 * PoC 902 — "Lissajous" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a pure math animation, every pixel a function of now_ms.
 * The a:b frequency ratio cycles 1:1, 1:2, 2:3, 3:4, 5:4 (one 6 s dwell
 * each) and the phase delta rotates slowly, so the curve morphs while the
 * pen keeps tracing it. All trig comes from the 32-step kso_sin32 table:
 * sin(a*t+delta) with t in [0, 32*lcm(a,b)) sweeps exactly one full period
 * of the closed Lissajous curve.
 *
 * Left:  full-period parametric polyline x = Ax*sin(a*t+delta),
 *        y = By*sin(b*t) inside a faint dotted bounding box, plus the pen
 *        dot at the current parameter position.
 * Right: the two 1-D components as oscilloscope strips on the left/right
 *        edges (x(t) and y(t) over a trailing time window, newest sample
 *        marked), with the "a:b" ratio and delta in degrees in the middle.
 */
#include "oled_canvas.h"

/* Left-half curve field: centre and amplitudes inside the dotted box. */
#define LX_CX   32
#define LX_CY   58
#define LX_AX   27
#define LX_BY   44
#define BOX_X0   4
#define BOX_X1  59
#define BOX_Y0  12
#define BOX_Y1 104

/* Right-half component strips: one column at each edge, time flowing down. */
#define STRIP_TOP    18
#define STRIP_ROWS   56
#define STRIP_STRIDE 2
#define STRIP_X_L    3
#define STRIP_X_R   60

/* Time bases (ms per one 1/32-turn phase step). */
#define RATIO_MS 6000u   /* dwell per a:b pair */
#define DELTA_MS  160u   /* delta rotation      */
#define PEN_MS     32u   /* pen / strip sweep   */

/* Ratio table; lcm(a,b) precomputed so the curve period is 32*lcm steps. */
static const uint8_t RAT_A[5]   = { 1, 1, 2, 3, 5 };
static const uint8_t RAT_B[5]   = { 1, 2, 3, 4, 4 };
static const uint8_t RAT_LCM[5] = { 1, 2, 6, 12, 20 };

/* Pick the current ratio pair and full-period length from now_ms. */
static void ratio_of(uint32_t now_ms, uint32_t *a, uint32_t *b, uint32_t *period) {
    uint32_t i = (now_ms / RATIO_MS) % 5u;
    *a = RAT_A[i];
    *b = RAT_B[i];
    *period = 32u * (uint32_t)RAT_LCM[i];   /* >= 32, never 0 */
}

/* One point of the curve: phase steps are 1/32 turn, sin range [-127,127]. */
static void point_at(uint32_t a, uint32_t b, uint32_t delta, uint32_t t,
                     int *x, int *y) {
    *x = LX_CX + (LX_AX * kso_sin32(a * t + delta)) / 127;
    *y = LX_CY - (LX_BY * kso_sin32(b * t)) / 127;   /* screen y grows down */
}

/* Faint bounding box: dotted perimeter, every third pixel. */
static void dotted_box(kso_canvas_t *c) {
    for (int x = BOX_X0; x <= BOX_X1; x += 3) {
        kso_px(c, x, BOX_Y0, true);
        kso_px(c, x, BOX_Y1, true);
    }
    for (int y = BOX_Y0; y <= BOX_Y1; y += 3) {
        kso_px(c, BOX_X0, y, true);
        kso_px(c, BOX_X1, y, true);
    }
}

/* "a:b" as a 3-char string. */
static void ratio_str(char *out, uint32_t a, uint32_t b) {
    out[0] = (char)('0' + (int)a);
    out[1] = ':';
    out[2] = (char)('0' + (int)b);
    out[3] = '\0';
}

/* Phase delta as degrees, 0..348 in 3 digits (32 steps = 360 deg). */
static void deg_str(char *out, uint32_t delta_phase) {
    uint32_t deg = (delta_phase % 32u) * 45u / 4u;
    out[0] = (char)('0' + (int)(deg / 100u));
    out[1] = (char)('0' + (int)((deg / 10u) % 10u));
    out[2] = (char)('0' + (int)(deg % 10u));
    out[3] = '\0';
}

/*
 * One component as an edge strip: rows are trailing samples of
 * sin(mul*t + delta), newest at the bottom and drawn 3 px wide.
 * t counts backwards with wrap-safe unsigned subtraction.
 */
static void strip(kso_canvas_t *c, uint32_t mul, uint32_t delta,
                  uint32_t t_now, int cx) {
    for (int y = STRIP_TOP; y < STRIP_TOP + STRIP_ROWS; y += 3) {
        kso_px(c, cx, y, true);                    /* dotted zero axis */
    }
    for (int i = 0; i < STRIP_ROWS; i++) {
        uint32_t t = t_now - (uint32_t)(STRIP_ROWS - 1 - i) * STRIP_STRIDE;
        int v = kso_sin32(mul * t + delta);
        int px = cx + (v * 2) / 127;               /* +-2 px deflection */
        int y = STRIP_TOP + i;
        if (i == STRIP_ROWS - 1) kso_hline(c, px - 1, y, 3, true);
        else kso_px(c, px, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t a, b, period;
    ratio_of(s->now_ms, &a, &b, &period);
    if (period == 0u) period = 32u;               /* guard, table >= 32 */
    uint32_t delta = s->now_ms / DELTA_MS;

    kso_draw_text_centered(c, 32, 2, "LISSAJOUS", true);
    dotted_box(c);

    /* Full-period polyline: t sweeps [0, period) in single phase steps. */
    int px, py, qx, qy;
    point_at(a, b, delta, 0u, &px, &py);
    for (uint32_t t = 1u; t < period; t++) {
        point_at(a, b, delta, t, &qx, &qy);
        kso_line(c, px, py, qx, qy, true);
        px = qx;
        py = qy;
    }
    point_at(a, b, delta, 0u, &qx, &qy);           /* close the loop */
    kso_line(c, px, py, qx, qy, true);

    /* Pen dot at the current parameter position. */
    uint32_t t_pen = (s->now_ms / PEN_MS) % period;
    point_at(a, b, delta, t_pen, &px, &py);
    kso_fill_circle(c, px, py, 2, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t a, b, period;
    ratio_of(s->now_ms, &a, &b, &period);
    if (period == 0u) period = 32u;
    (void)period;
    uint32_t delta = s->now_ms / DELTA_MS;
    uint32_t t_now = s->now_ms / PEN_MS;

    char rs[4], ds[4];
    ratio_str(rs, a, b);
    deg_str(ds, delta);

    kso_draw_text_centered(c, 32, 2, "SCOPE", true);
    kso_draw_text(c, 2, 10, "X", true);
    kso_draw_text(c, 60, 10, "Y", true);
    strip(c, a, delta, t_now, STRIP_X_L);        /* x = sin(a*t+delta) */
    strip(c, b, 0u,    t_now, STRIP_X_R);         /* y = sin(b*t)        */

    kso_draw_text_centered(c, 32, 80, "RATIO", true);
    kso_rect(c, 18, 89, 32, 13, true);
    kso_draw_text_centered(c, 32, 92, rs, true);
    kso_draw_text_centered(c, 32, 108, "DELTA", true);
    kso_draw_text_centered(c, 32, 117, ds, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
