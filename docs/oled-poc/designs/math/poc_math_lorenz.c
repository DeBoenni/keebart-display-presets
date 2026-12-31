// Animation: always
/*
 * PoC 907 - "Lorenz Attractor" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: every frame is a pure function of (state, now_ms). The
 * Lorenz system (sigma=10, rho=28, beta=8/3) is re-integrated in fixed
 * point from the fixed seed (1,1,1) on every frame for LZ_TOTAL steps;
 * a LZ_WIN-step window of that trajectory is drawn, and the window start
 * slides with now_ms, so the attractor crawls along its own path.
 * Fixed point: scale S=1024, dt=S/100, plain Euler; beta enters as
 * z*8/3, so every division is by a non-zero constant.
 *
 * Left:  XY projection - the classic butterfly - as dots inside a
 *        frame, the head of the window drawn as a small disc, plus the
 *        window counter "WIN nnn".
 * Right: XZ projection (the side view) as dots plus a "STEP nnn" readout.
 */
#include "oled_canvas.h"

#define LZ_S     1024              /* fixed-point scale */
#define LZ_DT    (LZ_S / 100)       /* dt = 0.01 real time, in fixed point */
#define LZ_SIGMA 10
#define LZ_RHO_S (28 * LZ_S)       /* rho in fixed point */
#define LZ_TOTAL 1400              /* steps simulated each frame */
#define LZ_WIN   300               /* steps drawn per frame */
#define LZ_SPAN  (LZ_TOTAL - LZ_WIN)
#define LZ_MS_PER_STEP 40u         /* window slides one step per 40 ms */

/* One fixed-point Euler step of dx=sigma(y-x), dy=x(rho-z)-y, dz=xy-beta*z. */
static void lorenz_step(int *x, int *y, int *z) {
    int dx = LZ_SIGMA * (*y - *x);
    int dy = (*x * (LZ_RHO_S - *z)) / LZ_S - *y;
    int dz = (*x * *y) / LZ_S - (*z * 8) / 3;   /* beta = 8/3 */
    *x += (dx * LZ_DT) / LZ_S;
    *y += (dy * LZ_DT) / LZ_S;
    *z += (dz * LZ_DT) / LZ_S;
}

/* Re-run the ODE from the fixed seed and plot window [start, start+LZ_WIN).
   xz=false plots the XY plane, xz=true the XZ plane; the last plotted
   point (the window head) gets a small disc so travel direction shows. */
static void plot_window(kso_canvas_t *c, int start, bool xz) {
    int x = LZ_S, y = LZ_S, z = LZ_S;              /* seed (1,1,1) */
    for (int i = 0; i < LZ_TOTAL; i++) {
        if (i >= start && i < start + LZ_WIN) {
            int px = 32 + (x * 28) / (20 * LZ_S);          /* x real * 1.4 */
            int py = xz ? 102 - (z * 13) / (8 * LZ_S)      /* z real * 1.625 */
                        : 63 - (y * 16) / (9 * LZ_S);       /* y real * 1.78 */
            if (i == start + LZ_WIN - 1) kso_fill_circle(c, px, py, 1, true);
            else kso_px(c, px, py, true);
        }
        lorenz_step(&x, &y, &z);
    }
}

/* Unsigned decimal text, no stdio. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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
    int start = (int)((s->now_ms / LZ_MS_PER_STEP) % (uint32_t)LZ_SPAN);

    kso_draw_text_centered(c, 32, 2, "LORENZ XY", true);
    kso_rect(c, 1, 10, 62, 104, true);
    plot_window(c, start, false);
    /* origin crosshair of the XY plane */
    kso_px(c, 31, 63, true); kso_px(c, 33, 63, true);
    kso_px(c, 32, 62, true); kso_px(c, 32, 64, true);
    kso_hline(c, 2, 117, 60, true);
    kso_draw_text(c, 2, 120, "WIN", true);
    draw_u32(c, 26, 120, (uint32_t)start);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int start = (int)((s->now_ms / LZ_MS_PER_STEP) % (uint32_t)LZ_SPAN);

    kso_draw_text_centered(c, 32, 2, "LORENZ XZ", true);
    kso_rect(c, 1, 10, 62, 96, true);
    plot_window(c, start, true);
    kso_hline(c, 2, 109, 60, true);
    kso_draw_text(c, 2, 114, "STEP", true);
    draw_u32(c, 32, 114, (uint32_t)start);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
