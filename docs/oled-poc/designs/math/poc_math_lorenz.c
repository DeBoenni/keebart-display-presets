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
 *
 * Motion: the window crawl is eased — the start position advances with
 *   ease-in-out over a 44 s cycle (slow at the ends, fast through the
 *   middle) instead of a linear 40 ms/step sawtooth, so the HERO butterfly
 *   breathes along its own path. The window dots ghost-fade through Bayer
 *   by age (oldest dim, head solid) — TEXTURE plus the physical
 *   follow-through of the trajectory. ANTICIPATION: during the last 100 ms
 *   of the cycle the head disc shrinks to a single pixel before the wrap;
 *   FOLLOW-THROUGH: the window materializes back through Bayer during the
 *   first 100 ms, and the WIN/STEP counters lag 100 ms behind the window.
 *   TEXTURE: the origin crosshair (left) and frame corners (right) breathe
 *   through Bayer on a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define LZ_S     1024              /* fixed-point scale */
#define LZ_DT    (LZ_S / 100)       /* dt = 0.01 real time, in fixed point */
#define LZ_SIGMA 10
#define LZ_RHO_S (28 * LZ_S)       /* rho in fixed point */
#define LZ_TOTAL 1400              /* steps simulated each frame */
#define LZ_WIN   300               /* steps drawn per frame */
#define LZ_SPAN  (LZ_TOTAL - LZ_WIN)
#define LZ_CYCLE_MS 44000u         /* eased window crawl cycle */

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

/* One fixed-point Euler step of dx=sigma(y-x), dy=x(rho-z)-y, dz=xy-beta*z. */
static void lorenz_step(int *x, int *y, int *z) {
    int dx = LZ_SIGMA * (*y - *x);
    int dy = (*x * (LZ_RHO_S - *z)) / LZ_S - *y;
    int dz = (*x * *y) / LZ_S - (*z * 8) / 3;   /* beta = 8/3 */
    *x += (dx * LZ_DT) / LZ_S;
    *y += (dy * LZ_DT) / LZ_S;
    *z += (dz * LZ_DT) / LZ_S;
}

/* Eased window start at cycle time cyc (ease-in-out over LZ_CYCLE_MS). */
static int start_at(uint32_t cyc) {
    int prog = (int)(cyc * 256u / LZ_CYCLE_MS);
    return (LZ_SPAN * ease_in_out(prog)) / 256;
}

/* Re-run the ODE from the fixed seed and plot window [start, start+LZ_WIN).
   xz=false plots the XY plane, xz=true the XZ plane. Window dots ghost-fade
   through Bayer by age; the head disc carries the anticipation shrink
   (head_r) and the follow-through materialize (fade). */
static void plot_window(kso_canvas_t *c, int start, bool xz, int fade, int head_r) {
    int x = LZ_S, y = LZ_S, z = LZ_S;              /* seed (1,1,1) */
    for (int i = 0; i < LZ_TOTAL; i++) {
        if (i >= start && i < start + LZ_WIN) {
            int px = 32 + (x * 28) / (20 * LZ_S);          /* x real * 1.4 */
            int py = xz ? 102 - (z * 13) / (8 * LZ_S)      /* z real * 1.625 */
                        : 63 - (y * 16) / (9 * LZ_S);       /* y real * 1.78 */
            if (i == start + LZ_WIN - 1) {
                if (fade >= 16) kso_fill_circle(c, px, py, head_r, true);
                else px_fade(c, px, py, fade);
            } else {
                int age = i - start;
                px_fade(c, px, py, ((6 + (age * 10) / LZ_WIN) * fade) / 16);
            }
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

/* Shared per-frame motion state. */
struct lmotion {
    int start;
    int start_lag;
    int fade;
    int head_r;
};

static void motion_at(uint32_t now_ms, struct lmotion *lm) {
    uint32_t cyc = now_ms % LZ_CYCLE_MS;
    lm->start = start_at(cyc);
    /* follow-through: counters lag 100 ms behind the window */
    lm->start_lag = start_at(cyc > 100u ? cyc - 100u : 0u);
    lm->fade = 16;
    if (cyc < 200u) lm->fade = (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    /* anticipation: head shrinks to a pixel during the last 100 ms */
    lm->head_r = (cyc >= LZ_CYCLE_MS - 100u) ? 0 : 1;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    struct lmotion lm;
    motion_at(s->now_ms, &lm);

    kso_draw_text_centered(c, 32, 2, "LORENZ XY", true);
    kso_rect(c, 1, 10, 62, 104, true);
    plot_window(c, lm.start, false, lm.fade, lm.head_r);
    /* TEXTURE: origin crosshair breathing through Bayer (6.4 s) */
    int xlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    px_fade(c, 31, 63, xlevel); px_fade(c, 33, 63, xlevel);
    px_fade(c, 32, 62, xlevel); px_fade(c, 32, 64, xlevel);
    kso_hline(c, 2, 117, 60, true);
    kso_draw_text(c, 2, 120, "WIN", true);
    draw_u32(c, 26, 120, (uint32_t)lm.start_lag);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    struct lmotion lm;
    motion_at(s->now_ms, &lm);

    kso_draw_text_centered(c, 32, 2, "LORENZ XZ", true);
    kso_rect(c, 1, 10, 62, 96, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;
    px_fade(c, 1, 10, clevel);
    px_fade(c, 62, 10, clevel);
    px_fade(c, 1, 105, clevel);
    px_fade(c, 62, 105, clevel);
    plot_window(c, lm.start, true, lm.fade, lm.head_r);
    kso_hline(c, 2, 109, 60, true);
    kso_draw_text(c, 2, 114, "STEP", true);
    draw_u32(c, 32, 114, (uint32_t)lm.start_lag);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
