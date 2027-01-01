// Animation: always
/*
 * PoC 925 - "Harmonograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A damped 2-D harmonograph (damped
 * Lissajous): x(t) and y(t) are sums of two sine terms whose amplitude
 * decays to zero over the sweep, so the pen spirals into the centre. All
 * integer: kso_sin32 phases (32 steps per turn), amplitudes pre-scaled by
 * 127, damping as a Q8 factor. The sweep position comes from now_ms only,
 * so every frame is a pure function of (state, now_ms).
 *
 * Left:  the decaying figure drawn as a solid polyline, growing from
 *        t=0 up to the current pen step, with a progress bar and the
 *        x frequency pair "F3.4".
 * Right: the full damped trail as dots, a big live pen dot at the
 *        current t, two amplitude bars for |x| and |y|, and the
 *        frequency text "3.4 4.5".
 *
 * Motion: the 6 s cycle is 5000 ms of sweep plus a 100 ms hold at the
 *   centre (hold discipline). The amplitude decay is ease-out (fast
 *   initial decay, long gentle tail — an exponential feel) instead of
 *   linear, so the HERO spiral tightens organically. ANTICIPATION: during
 *   the last 100 ms of the cycle the pen dot shrinks 1 px before the
 *   restart; FOLLOW-THROUGH: it fades back in through the Bayer matrix
 *   during the first 100 ms, and the T counter lags 100 ms behind the
 *   pen. SUPPORT stagger: the Y amplitude bar reflects the pen position
 *   100 ms behind the X bar. TEXTURE: the right-half ghost trail fades
 *   through Bayer by age (older dimmer). All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define H_STEPS   500          /* pen steps in one full sweep */
#define H_STEP_MS 10u          /* wall-clock ms per pen step */
#define H_CYCLE   600u         /* steps per cycle: 500 sweep + 100 hold */
#define H_CYCLE_MS 6000u       /* 600 steps x 10 ms (100 ms quantum) */
#define H_CX_L    32
#define H_CY_L    53
#define H_CX_R    32
#define H_CY_R    48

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

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Current pen step: sweep advances one step every 10 ms, holds at H_STEPS. */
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
 * The decay is ease-out: fast initial decay, long gentle tail.
 */
static void hpoint(int t, int cx, int cy, int *ox, int *oy) {
    uint32_t tx = (uint32_t)t;
    uint32_t phx1 = (3u * tx) >> 4;              /* f1 = 3 */
    uint32_t phx2 = ((4u * tx) >> 4) + 8u;       /* f2 = 4, +90 deg */
    uint32_t phy1 = ((4u * tx) >> 4) + 16u;     /* g1 = 4, +180 deg */
    uint32_t phy2 = (5u * tx) >> 4;             /* g2 = 5 */
    int damp = 256 - ease_out((int)((tx * 256u) / (uint32_t)H_STEPS));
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
    /* follow-through: the T counter lags 100 ms (10 steps) behind the pen */
    int cur_lag = (cur >= 10) ? cur - 10 : 0;

    kso_draw_text_centered(c, 32, 2, "HARMONO", true);
    kso_rect(c, 2, 10, 60, 88, true);

    /* Solid polyline from t=0 to the current pen step (HERO spiral). */
    int px, py, qx, qy;
    hpoint(0, H_CX_L, H_CY_L, &px, &py);
    kso_px(c, px, py, true);
    for (int t = 1; t <= cur; t++) {
        hpoint(t, H_CX_L, H_CY_L, &qx, &qy);
        kso_line(c, px, py, qx, qy, true);
        px = qx;
        py = qy;
    }

    /* Sweep progress: outlined track with a filled portion (telemetry:
     * stays linear on purpose). */
    kso_rect(c, 3, 102, 58, 5, true);
    int w = cur * 56 / H_STEPS;
    if (w > 56) w = 56;
    if (w > 0) kso_fill_rect(c, 4, 103, w, 3, true);

    char n[4];
    dec3(n, (uint32_t)cur_lag);
    kso_draw_text(c, 3, 114, "T", true);
    kso_draw_text(c, 12, 114, n, true);
    kso_draw_text(c, 34, 114, "F3.4", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % H_CYCLE_MS;
    int cur = hcur(s->now_ms);
    /* SUPPORT stagger: the Y bar reflects the pen 100 ms behind the X bar */
    int cur_lag = (cur >= 10) ? cur - 10 : 0;

    kso_draw_text_centered(c, 32, 2, "PEN", true);
    kso_rect(c, 2, 10, 60, 78, true);

    /* The whole damped trail, ghost-fading through Bayer by age (TEXTURE:
     * older dots dimmer, newer brighter). */
    for (int t = 0; t < H_STEPS; t += 3) {
        int x, y;
        hpoint(t, H_CX_R, H_CY_R, &x, &y);
        px_fade(c, x, y, 4 + (t * 10) / H_STEPS);   /* 4..13 */
    }

    /* Live pen: big dot at the current step, fatter when typing fast.
     * Anticipation: shrinks 1 px during the last 100 ms of the cycle.
     * Follow-through: fades in through Bayer during the first 100 ms. */
    int px, py;
    hpoint(cur, H_CX_R, H_CY_R, &px, &py);
    int r = s->wpm >= 60 ? 4 : 3;
    if (cyc >= H_CYCLE_MS - 100u) r -= 1;
    int pfade = 16;
    if (cyc < 200u) pfade = (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    if (pfade >= 16) kso_fill_circle(c, px, py, r, true);
    else px_fade(c, px, py, pfade);

    /* Amplitude bars: X from the live pen, Y from the pen 100 ms ago. */
    int wx = px - H_CX_R;
    if (wx < 0) wx = -wx;
    wx = wx * 48 / 28;
    if (wx > 48) wx = 48;
    int lx, ly;
    hpoint(cur_lag, H_CX_R, H_CY_R, &lx, &ly);
    int wy = ly - H_CY_R;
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
