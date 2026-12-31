// Animation: always
/*
 * PoC 901 - "Epicycles" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Fourier epicycles in the spirit of the
 * square-wave drawing: a chain of arms rotating head-to-tail, arm k with
 * amplitude ~1/(2k-1), and a pen at the chain tip that unrolls into a
 * horizontally scrolling wave band. Everything is integer math on the
 * 32-step sine table (amplitudes are scaled by 127, then divided), all
 * motion derives from now_ms, and the harmonic count N cycles 1..6.
 *
 * Left:  six-arm chain above a bottom band; the pen tip traces the
 *        square-wave approximation y = sum sin((2k-1)p)/(2k-1), scrolling
 *        with now_ms, N shown as pips.
 * Right: the same kind of chain below a top band tracing the
 *        triangle-wave approximation (alternating harmonic signs,
 *        amplitudes 1/(2k-1)^2), plus an "N=n" readout and the pen dot.
 */
#include "oled_canvas.h"

#define PHASE_DIV    30u    /* ms per 1/32 turn of the fundamental        */
#define N_PERIOD_MS  1500u  /* ms each harmonic count N stays on screen     */
#define SIN_SCALE    127    /* fixed-point scale of kso_sin32                */
#define ACC_DIV      (SIN_SCALE * SIN_SCALE)

/* Left half: chain over a bottom band, pen at the band's right edge. */
#define L_PIV_X   32
#define L_PIV_Y   48
#define L_AMP0    17        /* first arm amplitude in px (1/(2k-1) chain)   */
#define L_BAND_Y0 86
#define L_BAND_H  40
#define L_PEN_X   61

/* Right half: band on top, chain below, pen at the band's left edge. */
#define R_PIV_X   32
#define R_PIV_Y   80
#define R_AMP0    18        /* first arm amplitude in px (triangle chain)  */
#define R_BAND_Y0 11
#define R_BAND_H  36
#define R_PEN_X   2

/* Arm k amplitude in 1/127 px fixed point: amp0*127/(2k-1), or amp0*127/(2k-1)^2
 * for the triangle chain (alternating signs applied by the caller). */
static int arm_amp_fp(int k, int amp0, bool tri) {
    int d = 2 * k - 1;
    int a = amp0 * SIN_SCALE;
    if (tri) return a / (d * d);
    return a / d;
}

/* Signed vertical offset (px) of the chain tip at phase ph:
 * sum over arms of (+/-) amp_k * sin((2k-1)*ph), accumulated in fixed
 * point and divided once so sub-pixel arms still add up. */
static int tip_offset(uint32_t ph, int n, int amp0, bool tri) {
    int acc = 0;
    for (int k = 1; k <= n; k++) {
        int s = kso_sin32((uint32_t)(2 * k - 1) * ph);
        if (tri && (k & 1) == 0) s = -s;      /* alternating harmonic signs */
        acc += arm_amp_fp(k, amp0, tri) * s;
    }
    return acc / ACC_DIV;
}

/* Draw the epicycle chain for phase ph: a circle per arm at its joint, an
 * arm line joint-to-joint, and a dot on every joint. Returns the tip. */
static void draw_chain(kso_canvas_t *c, uint32_t ph, int n, int amp0, bool tri,
                       int piv_x, int piv_y, int *tx, int *ty) {
    int jx = 0, jy = 0;                 /* joint offset, 1/ACC_DIV px units */
    int cx = piv_x, cy = piv_y;
    kso_fill_circle(c, piv_x, piv_y, 1, true);
    for (int k = 1; k <= n; k++) {
        int a = arm_amp_fp(k, amp0, tri);
        int r = a / SIN_SCALE;          /* circle radius in whole px */
        if (r >= 1) {
            int lx = cx + r, ly = cy;   /* s = 0 point closes the 32-gon */
            for (int s = 1; s <= 32; s++) {
                int px = cx + (r * kso_sin32((uint32_t)s + 8u)) / SIN_SCALE;
                int py = cy - (r * kso_sin32((uint32_t)s)) / SIN_SCALE;
                kso_line(c, lx, ly, px, py, true);
                lx = px; ly = py;
            }
        }
        jx += a * kso_sin32((uint32_t)(2 * k - 1) * ph + 8u);   /* cos */
        jy += a * kso_sin32((uint32_t)(2 * k - 1) * ph);         /* sin */
        int nx = piv_x + jx / ACC_DIV;
        int ny = piv_y - jy / ACC_DIV;
        kso_line(c, cx, cy, nx, ny, true);
        kso_fill_circle(c, nx, ny, 1, true);
        cx = nx; cy = ny;
    }
    *tx = cx;
    *ty = cy;
}

/* Scrolling wave band in a framed strip: one pixel column per x, phase
 * advancing away from the pen column so the wave slides with now_ms. */
static void draw_band(kso_canvas_t *c, uint32_t ph, int n, int amp0, bool tri,
                      int y0, int h, int pen_x, bool pen_right) {
    int mid = y0 + h / 2;
    kso_rect(c, 1, y0, 62, h, true);
    for (int x = 2; x <= 61; x++) {
        int d = pen_right ? (pen_x - x) : (x - pen_x);
        uint32_t phx = ph + (uint32_t)d;
        int y = mid - tip_offset(phx, n, amp0, tri);
        kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t ph = (s->now_ms / PHASE_DIV) & 31u;
    int n = 1 + (int)((s->now_ms / N_PERIOD_MS) % 6u);
    int tx, ty;

    kso_draw_text_centered(c, 32, 2, "SQUARE", true);
    draw_chain(c, ph, n, L_AMP0, false, L_PIV_X, L_PIV_Y, &tx, &ty);

    int pen_y = L_BAND_Y0 + L_BAND_H / 2 - tip_offset(ph, n, L_AMP0, false);
    kso_line(c, tx, ty, L_PEN_X, pen_y, true);      /* tip to pen connector */
    draw_band(c, ph, n, L_AMP0, false, L_BAND_Y0, L_BAND_H, L_PEN_X, true);
    kso_fill_circle(c, L_PEN_X, pen_y, 1, true);   /* the pen dot */

    for (int i = 0; i < n; i++) {                  /* N as pips */
        kso_fill_rect(c, 3 + i * 6, 12, 4, 4, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t ph = (s->now_ms / PHASE_DIV) & 31u;
    int n = 1 + (int)((s->now_ms / N_PERIOD_MS) % 6u);
    int tx, ty;

    kso_draw_text_centered(c, 32, 2, "TRI", true);
    draw_band(c, ph, n, R_AMP0, true, R_BAND_Y0, R_BAND_H, R_PEN_X, false);

    int pen_y = R_BAND_Y0 + R_BAND_H / 2 - tip_offset(ph, n, R_AMP0, true);
    draw_chain(c, ph, n, R_AMP0, true, R_PIV_X, R_PIV_Y, &tx, &ty);
    kso_line(c, tx, ty, R_PEN_X, pen_y, true);
    kso_fill_circle(c, R_PEN_X, pen_y, 1, true);   /* the pen dot */

    char buf[4] = { 'N', '=', (char)('0' + n), '\0' };
    kso_draw_text(c, 2, 114, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
