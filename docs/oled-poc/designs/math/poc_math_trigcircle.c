// Animation: balanced
/*
 * PoC 927 - "Trig Circle" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a modest redraw cadence while awake. A unit-circle trig
 * lesson driven entirely by now_ms: theta advances one step of the 32-step
 * phase per 160 ms, so every frame is pure integer arithmetic on now_ms
 * and the same (state, now_ms) always yields the same picture.
 *
 * Left:  unit circle r=24 mid-field with the radius to the point at theta,
 *        dashed projections onto the x-axis (cos) and the y-axis (sin), the
 *        tangent segment at (r,0) for tan, and SIN/COS/TAN labels at the
 *        projection feet.
 * Right: numeric readout - SIN/COS in milli as signed 3-char strings
 *        (kso_sin32 * 100 / 127), TAN = sin*100/cos guarded at cos==0,
 *        DEG nnn from the 32-step angle, magnitude bars, and a phase rail
 *        with a travelling dot.
 */
#include "oled_canvas.h"

#define TC_CX      30
#define TC_CY      58
#define TC_R       24
#define TC_STEP_MS 160u   /* ms per 1/32 of a turn */

static int tc_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Circle outline: widest chord endpoint per row, no sqrt needed. */
static void tc_circle(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = r;
        while (dx > 0 && dx * dx + dy * dy > r * r) dx--;
        kso_px(c, cx + dx, cy + dy, true);
        kso_px(c, cx - dx, cy + dy, true);
    }
}

static void tc_dash_h(kso_canvas_t *c, int x0, int x1, int y) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    for (int x = x0; x <= x1; x += 3) kso_px(c, x, y, true);
}

static void tc_dash_v(kso_canvas_t *c, int x, int y0, int y1) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y <= y1; y += 3) kso_px(c, x, y, true);
}

static void tc_seg_h(kso_canvas_t *c, int x0, int x1, int y) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    kso_hline(c, x0, y, x1 - x0 + 1, true);
}

static void tc_seg_v(kso_canvas_t *c, int x, int y0, int y1) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    kso_vline(c, x, y0, y1 - y0 + 1, true);
}

/* Signed 3-char milli readout: sign + two digits, clamped to [-99, 99]. */
static void tc_milli3(char *out, int v) {
    v = tc_clamp(v, -99, 99);
    int a = v < 0 ? -v : v;
    out[0] = v < 0 ? '-' : '+';
    out[1] = (char)('0' + a / 10);
    out[2] = (char)('0' + a % 10);
    out[3] = '\0';
}

/* Zero-padded three digits, wraps at 1000. */
static void tc_dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* One readout row: name, 3-char value, and a magnitude bar (0..56 px). */
static void tc_row(kso_canvas_t *c, int y, const char *name, const char *val, int abs_milli) {
    int a = abs_milli > 100 ? 100 : abs_milli;
    kso_draw_text(c, 4, y, name, true);
    kso_draw_text(c, 34, y, val, true);
    kso_fill_rect(c, 4, y + 10, a * 56 / 100, 3, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int ph = (int)((s->now_ms / TC_STEP_MS) & 31u);
    int sn = kso_sin32((uint32_t)ph);        /* sin(theta), screen y up */
    int cs = kso_sin32((uint32_t)ph + 8u);  /* cos(theta) */

    int px = TC_CX + (TC_R * cs) / 127;     /* point on the circle */
    int py = TC_CY - (TC_R * sn) / 127;

    kso_draw_text_centered(c, 32, 2, "CIRCLE", true);
    tc_circle(c, TC_CX, TC_CY, TC_R);
    tc_dash_h(c, 4, 60, TC_CY);                          /* x-axis */
    tc_dash_v(c, TC_CX, TC_CY - TC_R - 4, TC_CY + TC_R + 4); /* y-axis */

    /* theta arc of radius 6, one dot per phase step up to ph */
    for (int k = 0; k <= ph; k++) {
        int ax = TC_CX + (6 * kso_sin32((uint32_t)k + 8u)) / 127;
        int ay = TC_CY - (6 * kso_sin32((uint32_t)k)) / 127;
        kso_px(c, ax, ay, true);
    }

    kso_line(c, TC_CX, TC_CY, px, py, true);  /* radius */
    tc_dash_v(c, px, py, TC_CY);               /* projection to x-axis */
    tc_dash_h(c, TC_CX, px, py);                /* projection to y-axis */
    tc_seg_h(c, TC_CX, px, TC_CY);             /* cos segment on x-axis */
    tc_seg_v(c, TC_CX, TC_CY, py);             /* sin segment on y-axis */
    kso_fill_circle(c, TC_CX, TC_CY, 1, true);
    kso_fill_circle(c, px, py, 2, true);

    /* tangent line at (r,0): x = cx+r; tan segment from (r,0) along it */
    int tx = TC_CX + TC_R;
    tc_dash_v(c, tx, TC_CY - TC_R, TC_CY + TC_R);
    int ty;
    if (cs == 0) ty = sn >= 0 ? TC_CY - 200 : TC_CY + 200; /* tan undefined */
    else ty = TC_CY - (TC_R * sn) / cs;
    ty = tc_clamp(ty, TC_CY - TC_R - 6, TC_CY + TC_R + 6);
    tc_seg_v(c, tx, TC_CY, ty);
    kso_fill_circle(c, tx, TC_CY, 1, true);

    kso_draw_text(c, 2, tc_clamp(py - 3, 12, 118), "SIN", true);
    kso_draw_text(c, tc_clamp(px, 2, 44), TC_CY + 5, "COS", true);
    kso_draw_text(c, 42, 14, "TAN", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int ph = (int)((s->now_ms / TC_STEP_MS) & 31u);
    int sn = kso_sin32((uint32_t)ph);
    int cs = kso_sin32((uint32_t)ph + 8u);

    int s_milli = sn * 100 / 127;
    int c_milli = cs * 100 / 127;
    bool t_inf = (cs == 0);                 /* guard tan division */
    int t_milli = t_inf ? 0 : sn * 100 / cs;

    char v[4];
    kso_draw_text_centered(c, 32, 2, "VALUES", true);
    tc_milli3(v, s_milli);
    tc_row(c, 18, "SIN", v, s_milli < 0 ? -s_milli : s_milli);
    tc_milli3(v, c_milli);
    tc_row(c, 38, "COS", v, c_milli < 0 ? -c_milli : c_milli);
    if (t_inf) {
        tc_row(c, 58, "TAN", "INF", 99);
    } else {
        tc_milli3(v, t_milli);
        tc_row(c, 58, "TAN", v, t_milli < 0 ? -t_milli : t_milli);
    }

    kso_hline(c, 2, 80, 60, true);
    tc_dec3(v, (uint32_t)((ph * 360) / 32));   /* degrees, 0..348 */
    kso_draw_text(c, 4, 88, "DEG", true);
    kso_draw_text(c, 28, 88, v, true);

    /* phase rail: full-turn line with quarter ticks and a moving dot */
    kso_draw_text(c, 4, 96, "PHASE", true);
    kso_hline(c, 4, 106, 56, true);
    for (int k = 0; k <= 4; k++) kso_vline(c, 4 + k * 14, 104, 5, true);
    kso_fill_circle(c, 4 + (ph * 56) / 32, 106, 2, true);

    kso_draw_marquee_centered(c, 2, 60, 118, s->layer_name, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
