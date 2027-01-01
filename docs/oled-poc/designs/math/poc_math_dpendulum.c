// Animation: always
/*
 * PoC 908 - "Double pendulum" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the frame is a pure function of (state, now_ms). A chaotic
 * double pendulum is integrated in fixed point (scale S = 1024, one full turn
 * of an angle = 32*S raw units, gravity g = 10*S, m1=m2=L1=L2=1, macro step
 * dt = S/60 split into SUB substeps) with the standard angular-acceleration
 * equations and sin/cos from kso_sin32. Every frame re-runs the simulation
 * from the fixed seed theta1 = 90 deg, theta2 = -90 deg for k steps, where
 * k never exceeds TOTAL = 900, and draws the last WINDOW = 200 steps, so no
 * mutable state survives between frames.
 *
 * Left:  pivot, both arms, both bobs, and the trail of the last 200 bob2
 *        positions inside a framed field.
 * Right: phase portrait polyline (theta1 vs theta2, wrapped to the turn)
 *        of the same window, plus the current angle readout in degrees.
 *
 * Motion: the simulation window slides through the precomputed trajectory
 *   with ease-in-out over a 23100 ms cycle (slow at the ends, fast in the
 *   middle) instead of a linear crawl — the HERO swing breathes. The trail
 *   ghost-fades through the Bayer matrix by age (oldest dim, newest solid),
 *   which is both the TEXTURE layer and the physical follow-through of the
 *   bob. Anticipation: during the last 100 ms of the cycle the lower bob
 *   shrinks one frame before the window wraps; follow-through: trail and
 *   bobs fade back in through the Bayer matrix during the first 100 ms.
 * SUPPORT: the right-half readout rows (T1, T2, WPM) re-reveal staggered
 *   100 ms apart after each wrap. The arms themselves swing on true circular
 *   arcs (inherent to the physics). All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define S       1024            /* fixed-point scale: 1.0 == 1024 */
#define TURN    (32 * S)        /* raw units per full turn (32 sin steps) */
#define TOTAL   900             /* max macro steps re-simulated per frame */
#define WINDOW  200             /* drawn window: last 200 macro steps */
#define SUB     4               /* substeps per macro step, dt = S/60 each */
#define WCLAMP  20480           /* |omega| clamp, omega stored as rad/s * S */
#define SIM_CYCLE_MS 23100u     /* eased window-slide cycle (100 ms quantum) */

#define PIV_X   32
#define PIV_Y   46
#define ARM1    13              /* arm lengths in px */
#define ARM2    15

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

/* Phase of a raw angle for kso_sin32: 32 steps per turn mapped onto S. */
static uint32_t ang_ph(int32_t a) {
    return (uint32_t)a >> 10;
}

static int ang_sin(int32_t a) {
    return kso_sin32(ang_ph(a));
}

static int ang_cos(int32_t a) {
    return kso_sin32(ang_ph(a) + 8u);
}

/* One integrator substep of the standard double-pendulum equations with
 * m1=m2=L1=L2=1 and g=10, all trig from the 32-step table (values +/-127).
 * Semi-implicit Euler: w += a*dt, then theta += w*dt. */
struct dsim {
    int32_t th1, th2;           /* raw angles, wrapped to [0, TURN) */
    int32_t w1, w2;             /* angular velocities, rad/s * S */
};

static void substep(struct dsim *p) {
    int32_t w1 = p->w1, w2 = p->w2;
    if (w1 > WCLAMP) w1 = WCLAMP;
    else if (w1 < -WCLAMP) w1 = -WCLAMP;
    if (w2 > WCLAMP) w2 = WCLAMP;
    else if (w2 < -WCLAMP) w2 = -WCLAMP;

    int32_t d = p->th1 - p->th2;
    int s1 = ang_sin(p->th1), c1 = ang_cos(p->th1);
    int sd = ang_sin(d), cd = ang_cos(d);
    int s12 = ang_sin(p->th1 - 2 * p->th2);
    int c2d = ang_cos(2 * d);
    int den = 3 * 127 - c2d;            /* in [254, 508], guarded anyway */
    if (den < 1) den = 1;

    int u1 = (w1 * w1) / S;             /* omega^2 * S */
    int u2 = (w2 * w2) / S;
    int w2cd = (u2 * cd) / S;            /* omega2^2 * cos(d), 127-scale */
    int w1c1 = (u1 * c1) / S;            /* omega1^2 * cos(th1), 127-scale */
    int num1 = -30 * s1 - 10 * s12 - (2 * sd * (w2cd + w1c1)) / 127;
    int t2a = (2 * u1 * 127) / S + 20 * c1 + w2cd;
    int num2 = (2 * sd * t2a) / 127;

    int a1 = num1 / den;                 /* rad/s^2 */
    int a2 = num2 / den;
    w1 += (a1 * S) / (60 * SUB);        /* dt = 1/60 s per macro step */
    w2 += (a2 * S) / (60 * SUB);
    if (w1 > WCLAMP) w1 = WCLAMP;
    else if (w1 < -WCLAMP) w1 = -WCLAMP;
    if (w2 > WCLAMP) w2 = WCLAMP;
    else if (w2 < -WCLAMP) w2 = -WCLAMP;

    /* theta += w*dt, wrapped to one turn (mask, TURN is a power of two) */
    p->th1 = (int32_t)((uint32_t)(p->th1 + (w1 * 87) / (1024 * SUB)) & 32767u);
    p->th2 = (int32_t)((uint32_t)(p->th2 + (w2 * 87) / (1024 * SUB)) & 32767u);
    p->w1 = w1;
    p->w2 = w2;
}

/* Re-run the simulation from the fixed seed for k steps (k <= TOTAL) and
 * record the wrapped angle phases of the last WINDOW steps. */
static void simulate(uint32_t k, uint8_t *p1, uint8_t *p2) {
    struct dsim st;
    st.th1 = 8 * S;                     /* 90 deg */
    st.th2 = -8 * S;                    /* -90 deg */
    st.w1 = 0;
    st.w2 = 0;
    int n = 0;
    for (uint32_t i = 0; i < k; i++) {
        for (int j = 0; j < SUB; j++) substep(&st);
        if (i + WINDOW >= k) {
            p1[n] = (uint8_t)(ang_ph(st.th1) & 31u);
            p2[n] = (uint8_t)(ang_ph(st.th2) & 31u);
            n++;
        }
    }
}

/* Shared per-frame motion state: eased window position k, wrap fade level
 * (follow-through materialize) and the bob radius (anticipation shrink). */
struct dmotion {
    uint32_t k;
    int fade;
    int bob_r;
};

static void motion_at(uint32_t now_ms, uint8_t wpm, struct dmotion *dm) {
    uint32_t tsw = now_ms % SIM_CYCLE_MS;
    int prog = (int)(tsw * 256u / SIM_CYCLE_MS);
    dm->k = WINDOW + (uint32_t)(((TOTAL - WINDOW) * ease_in_out(prog)) / 256);
    /* follow-through: trail and bobs materialize through Bayer over the
     * first 200 ms after the wrap (reads at 10 fps) */
    dm->fade = 16;
    if (tsw < 200u) dm->fade = (ease_out((int)(tsw * 256u / 200u)) * 16) / 256;
    /* anticipation: lower bob shrinks one frame before the wrap */
    int r = wpm >= 60u ? 3 : 2;
    dm->bob_r = (tsw >= SIM_CYCLE_MS - 100u) ? r - 1 : r;
}

/* Bob2 position (px) from pivot; y grows downward, theta=0 hangs. */
static int bob_x(uint8_t p1v, uint8_t p2v) {
    return PIV_X + (ARM1 * kso_sin32(p1v) + ARM2 * kso_sin32(p2v)) / 127;
}

static int bob_y(uint8_t p1v, uint8_t p2v) {
    return PIV_Y + (ARM1 * kso_sin32(p1v + 8u) + ARM2 * kso_sin32(p2v + 8u)) / 127;
}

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

/* Signed degrees of a wrapped phase p in [0,32), as "-90" / "168". */
static void deg_text(char *out, uint8_t p) {
    int deg = ((int)p * 45) / 4;        /* 0..348 */
    if (p >= 16u) deg -= 360;
    int i = 0;
    if (deg < 0) { out[i++] = '-'; deg = -deg; }
    out[i++] = (char)('0' + deg / 100);
    out[i++] = (char)('0' + (deg / 10) % 10);
    out[i++] = (char)('0' + deg % 10);
    out[i] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    struct dmotion dm;
    motion_at(s->now_ms, s->wpm, &dm);
    uint8_t p1[WINDOW], p2[WINDOW];
    simulate(dm.k, p1, p2);

    kso_draw_text_centered(c, 32, 2, "DPEND", true);
    kso_rect(c, 1, 12, 62, 90, true);

    /* trail: the last WINDOW bob2 positions, ghost-fading through the Bayer
     * matrix by age (TEXTURE + physical follow-through of the bob) */
    for (int i = 0; i < WINDOW; i++) {
        int level = (6 + (i * 10) / WINDOW) * dm.fade / 16;
        px_fade(c, bob_x(p1[i], p2[i]), bob_y(p1[i], p2[i]), level);
    }

    /* arms and bobs at the newest step; arms swing on true circular arcs */
    int x1 = PIV_X + (ARM1 * kso_sin32(p1[WINDOW - 1])) / 127;
    int y1 = PIV_Y + (ARM1 * kso_sin32(p1[WINDOW - 1] + 8u)) / 127;
    int x2 = bob_x(p1[WINDOW - 1], p2[WINDOW - 1]);
    int y2 = bob_y(p1[WINDOW - 1], p2[WINDOW - 1]);
    kso_line(c, PIV_X, PIV_Y, x1, y1, true);
    kso_line(c, x1, y1, x2, y2, true);
    kso_fill_circle(c, PIV_X, PIV_Y, 2, true);
    if (dm.fade >= 16) {
        kso_fill_circle(c, x1, y1, 2, true);
        kso_fill_circle(c, x2, y2, dm.bob_r, true);
    } else {
        px_fade(c, x1, y1, dm.fade);
        px_fade(c, x2, y2, dm.fade);
    }

    kso_hline(c, 3, 104, 58, true);
    kso_draw_text_centered(c, 32, 108, "TRAIL 200", true);
    kso_draw_text(c, 4, 118, "K", true);
    draw_u32(c, 16, 118, dm.k);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    struct dmotion dm;
    motion_at(s->now_ms, s->wpm, &dm);
    uint8_t p1[WINDOW], p2[WINDOW];
    simulate(dm.k, p1, p2);
    uint32_t tsw = s->now_ms % SIM_CYCLE_MS;

    kso_draw_text_centered(c, 32, 2, "PHASE", true);
    kso_rect(c, 3, 12, 58, 84, true);            /* plot frame x 3..60, y 12..95 */
    kso_hline(c, 4, 54, 56, true);               /* axes through phase (16,16) */
    kso_vline(c, 32, 13, 82, true);

    /* phase portrait polyline: theta1 -> x, theta2 -> y, wrapped to a turn */
    for (int i = 1; i < WINDOW; i++) {
        int x0 = 4 + (p1[i - 1] * 56) / 32;
        int y0 = 13 + (p2[i - 1] * 82) / 32;
        int x1 = 4 + (p1[i] * 56) / 32;
        int y1 = 13 + (p2[i] * 82) / 32;
        kso_line(c, x0, y0, x1, y1, true);
    }
    int cx = 4 + (p1[WINDOW - 1] * 56) / 32;
    int cy = 13 + (p2[WINDOW - 1] * 82) / 32;
    if (dm.fade >= 16) kso_fill_circle(c, cx, cy, 2, true);
    else px_fade(c, cx, cy, dm.fade);

    /* angle readout of the newest step, degrees; SUPPORT rows re-reveal
     * staggered 100 ms apart after each wrap (T1, then T2, then WPM) */
    char b1[8], b2[8];
    deg_text(b1, p1[WINDOW - 1]);
    deg_text(b2, p2[WINDOW - 1]);
    kso_hline(c, 3, 99, 58, true);
    kso_draw_text(c, 4, 104, "T1", true);
    kso_draw_text(c, 22, 104, b1, true);
    if (tsw >= 100u) {
        kso_draw_text(c, 4, 114, "T2", true);
        kso_draw_text(c, 22, 114, b2, true);
    }
    if (tsw >= 200u) {
        kso_draw_text(c, 4, 122, "WPM", true);
        draw_u32(c, 28, 122, s->wpm);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
