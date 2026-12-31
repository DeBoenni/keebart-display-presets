// Animation: always
/*
 * PoC 925 - "Harmonograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A damped 2-D harmonograph (damped
 * Lissajous): x(t) and y(t) are sums of two sine terms whose amplitude
 * decays linearly to zero over the sweep, so the pen spirals into the
 * centre. All integer: kso_sin32 phases (32 steps per turn), amplitudes
 * pre-scaled by 127, damping as a Q8 factor damp = 256 - t*256/T.
 * The sweep position comes from now_ms only, so every frame is a pure
 * function of (state, now_ms).
 *
 * Left:  the decaying figure drawn as a solid polyline, growing from
 *        t=0 up to the current pen step, with a progress bar and the
 *        x frequency pair "F3.4".
 * Right: the full damped trail as dots, a big live pen dot at the
 *        current t, two amplitude bars for |x| and |y|, and the
 *        frequency text "3.4 4.5".
 */
#include "oled_canvas.h"

#define H_STEPS   512          /* pen steps in one full sweep (T) */
#define H_STEP_MS 8u           /* wall-clock ms per pen step */
#define H_CYCLE   576u         /* sweep + short hold at the centre */
#define H_CX_L    32
#define H_CY_L    53
#define H_CX_R    32
#define H_CY_R    48

/* Current pen step: sweep advances one step every 8 ms, holds at T. */
static int hcur(uint32_t now_ms) {
    uint32_t raw = (now_ms / H_STEP_MS) % H_CYCLE;
    if (raw > (uint32_t)H_STEPS) return H_STEPS;
    return (int)raw;
}

/*
 * One harmonograph point at step t.
 * x = A1*sin(3t+p1) + A2*sin(4t+p2), y = B1*sin(4t+q1) + B2*sin(5t+q2),
 * each term scaled by the Q8 decay damp (phase unit = 1/32 turn, so the
 * frequency multiplies t and is shifted down by 4 to land in steps).
 */
static void hpoint(int t, int cx, int cy, int *ox, int *oy) {
    uint32_t tx = (uint32_t)t;
    uint32_t phx1 = (3u * tx) >> 4;              /* f1 = 3 */
    uint32_t phx2 = ((4u * tx) >> 4) + 8u;       /* f2 = 4, +90 deg */
    uint32_t phy1 = ((4u * tx) >> 4) + 16u;     /* g1 = 4, +180 deg */
    uint32_t phy2 = (5u * tx) >> 4;             /* g2 = 5 */
    int damp = 256 - (int)((tx * 256u) / (uint32_t)H_STEPS);
    if (damp < 0) damp = 0;                      /* clamp, never negative */
    int sx = kso_sin32(phx1) * 18 / 127 + kso_sin32(phx2) * 10 / 127;
    int sy = kso_sin32(phy1) * 20 / 127 + kso_sin32(phy2) * 8 / 127;
    *ox = cx + (sx * damp) / 256;                /* Q8 multiply-and-shift */
    *oy = cy + (sy * damp) / 256;
}

/* Zero-padded three-digit counter, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cur = hcur(s->now_ms);

    kso_draw_text_centered(c, 32, 2, "HARMONO", true);
    kso_rect(c, 2, 10, 60, 88, true);

    /* Solid polyline from t=0 to the current pen step. */
    int px, py, qx, qy;
    hpoint(0, H_CX_L, H_CY_L, &px, &py);
    kso_px(c, px, py, true);
    for (int t = 1; t <= cur; t++) {
        hpoint(t, H_CX_L, H_CY_L, &qx, &qy);
        kso_line(c, px, py, qx, qy, true);
        px = qx;
        py = qy;
    }

    /* Sweep progress: outlined track with a filled portion. */
    kso_rect(c, 3, 102, 58, 5, true);
    int w = cur * 56 / H_STEPS;
    if (w > 56) w = 56;
    if (w > 0) kso_fill_rect(c, 4, 103, w, 3, true);

    char n[4];
    dec3(n, (uint32_t)cur);
    kso_draw_text(c, 3, 114, "T", true);
    kso_draw_text(c, 12, 114, n, true);
    kso_draw_text(c, 34, 114, "F3.4", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cur = hcur(s->now_ms);

    kso_draw_text_centered(c, 32, 2, "PEN", true);
    kso_rect(c, 2, 10, 60, 78, true);

    /* The whole damped trail, dotted so it reads as a ghost of the curve. */
    for (int t = 0; t < H_STEPS; t += 3) {
        int x, y;
        hpoint(t, H_CX_R, H_CY_R, &x, &y);
        kso_px(c, x, y, true);
    }

    /* Live pen: big dot at the current step, fatter when typing fast. */
    int px, py;
    hpoint(cur, H_CX_R, H_CY_R, &px, &py);
    int r = s->wpm >= 60 ? 4 : 3;
    kso_fill_circle(c, px, py, r, true);

    /* Amplitude bars for |x| and |y| of the current pen position. */
    int wx = px - H_CX_R;
    if (wx < 0) wx = -wx;
    wx = wx * 48 / 28;
    if (wx > 48) wx = 48;
    int wy = py - H_CY_R;
    if (wy < 0) wy = -wy;
    wy = wy * 48 / 28;
    if (wy > 48) wy = 48;

    kso_draw_text(c, 2, 93, "X", true);
    kso_rect(c, 10, 92, 50, 7, true);
    if (wx > 0) kso_fill_rect(c, 11, 93, wx, 5, true);
    kso_draw_text(c, 2, 105, "Y", true);
    kso_rect(c, 10, 104, 50, 7, true);
    if (wy > 0) kso_fill_rect(c, 11, 105, wy, 5, true);

    kso_draw_text_centered(c, 32, 118, "3.4 4.5", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
