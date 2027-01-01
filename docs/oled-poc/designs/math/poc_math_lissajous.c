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
 *
 * Motion: ratio changes are 300 ms crossfades — the previous ratio's curve
 *   ghosts out as Bayer dots with ease-out while the new curve (HERO)
 *   draws solid. The pen sweeps the full closed curve once per 6 s slot
 *   with ease-in-out (slow at the ends, fast through the middle) instead
 *   of a linear crawl; ANTICIPATION: it shrinks one frame during the last
 *   100 ms of the slot, FOLLOW-THROUGH: it fades in through Bayer during
 *   the first 100 ms. SUPPORT stagger: the right-half readout chrome
 *   re-reveals 100 ms apart at each slot start (RATIO at +100 ms, DELTA at
 *   +200 ms), the ratio string shows the previous pair until 400 ms, and
 *   the delta value lags 100 ms. TEXTURE: the dotted bounding box breathes
 *   through Bayer on a 6.4 s loop; the scope strips keep their linear
 *   sweep (continuous ambient, one sample per 100 ms frame). All beats
 *   quantized to 100 ms.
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
#define XFADE_MS 300u    /* Bayer ghost crossfade between ratios */
#define DELTA_MS  100u   /* delta rotation (100 ms quantum) */
#define PEN_MS    100u   /* scope strip sample clock (1 frame) */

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

/* Faint bounding box: dotted perimeter, every third pixel, breathing
 * through Bayer at `level` (TEXTURE). */
static void dotted_box(kso_canvas_t *c, int level) {
    for (int x = BOX_X0; x <= BOX_X1; x += 3) {
        px_fade(c, x, BOX_Y0, level);
        px_fade(c, x, BOX_Y1, level);
    }
    for (int y = BOX_Y0; y <= BOX_Y1; y += 3) {
        px_fade(c, BOX_X0, y, level);
        px_fade(c, BOX_X1, y, level);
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
    uint32_t t_in = s->now_ms % RATIO_MS;
    uint32_t slot = s->now_ms / RATIO_MS;
    uint32_t pi = (slot + 4u) % 5u;               /* previous ratio index */

    kso_draw_text_centered(c, 32, 2, "LISSAJOUS", true);
    dotted_box(c, 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127);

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

    /* follow-through: the previous ratio's curve ghosts out as Bayer dots
     * with ease-out over the first 300 ms of the slot */
    if (t_in < XFADE_MS) {
        int lvl = 16 - (ease_out((int)(t_in * 256u / XFADE_MS)) * 16) / 256;
        uint32_t pperiod = 32u * (uint32_t)RAT_LCM[pi];
        for (uint32_t t = 0u; t < pperiod; t += 2u) {
            point_at(RAT_A[pi], RAT_B[pi], delta, t, &qx, &qy);
            px_fade(c, qx, qy, lvl);
        }
    }

    /* Pen dot: eased sweep of the full curve once per slot (ease-in-out);
     * anticipation shrink during the last 100 ms, Bayer fade-in during
     * the first 100 ms (follow-through). */
    uint32_t t_pen = (uint32_t)((period *
        (uint32_t)ease_in_out((int)(t_in * 256u / RATIO_MS))) / 256u);
    if (t_pen >= period) t_pen = period - 1u;
    point_at(a, b, delta, t_pen, &px, &py);
    int pr = (t_in >= RATIO_MS - 100u) ? 1 : 2;
    int pfade = 16;
    if (t_in < 200u) pfade = (ease_out((int)(t_in * 256u / 200u)) * 16) / 256;
    if (pfade >= 16) kso_fill_circle(c, px, py, pr, true);
    else px_fade(c, px, py, pfade);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t a, b, period;
    ratio_of(s->now_ms, &a, &b, &period);
    if (period == 0u) period = 32u;
    (void)period;
    uint32_t t_in = s->now_ms % RATIO_MS;
    uint32_t slot = s->now_ms / RATIO_MS;
    uint32_t delta = s->now_ms / DELTA_MS;
    uint32_t t_now = s->now_ms / PEN_MS;

    /* follow-through: the ratio string shows the previous pair until the
     * crossfade has landed plus one frame (400 ms); delta lags 100 ms */
    uint32_t ri = (t_in < 400u) ? (slot + 4u) % 5u : slot % 5u;
    char rs[4], ds[4];
    ratio_str(rs, RAT_A[ri], RAT_B[ri]);
    deg_str(ds, (s->now_ms - 100u) / DELTA_MS);

    kso_draw_text_centered(c, 32, 2, "SCOPE", true);
    kso_draw_text(c, 2, 10, "X", true);
    kso_draw_text(c, 60, 10, "Y", true);
    strip(c, a, delta, t_now, STRIP_X_L);        /* x = sin(a*t+delta) */
    strip(c, b, 0u,    t_now, STRIP_X_R);         /* y = sin(b*t)        */

    /* SUPPORT stagger: readout chrome re-reveals 100 ms apart at each
     * slot start (RATIO at +100 ms, DELTA at +200 ms) */
    if (t_in >= 100u) {
        kso_draw_text_centered(c, 32, 80, "RATIO", true);
        kso_rect(c, 18, 89, 32, 13, true);
        kso_draw_text_centered(c, 32, 92, rs, true);
    }
    if (t_in >= 200u) {
        kso_draw_text_centered(c, 32, 108, "DELTA", true);
        kso_draw_text_centered(c, 32, 117, ds, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
