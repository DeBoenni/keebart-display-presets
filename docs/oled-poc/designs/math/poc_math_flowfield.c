// Animation: always
/*
 * PoC 915 — "Math Flowfield" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: an analytic vector field F(x,y,t) built from two kso_sin32
 * terms is sampled directly at every grid point — no integration state, no
 * mutable statics, so each frame is a pure function of now_ms.
 * F = ( sin32(3x + t/7), sin32(3y - t/11) ), components in [-127,127].
 *
 * Left:  arrow grid every 8 px, each arrow pointing along F, plus 24
 *        particles riding analytic orbits p_i(t) = base_i + amp*sin32(...)
 *        with a 6-step trail evaluated at earlier t offsets. WPM only
 *        stretches the arrows (intensity), never the layout.
 * Right: denser arrow grid (every 6 px) plus 3 dotted streamlines marched
 *        through F from fixed seeds for 24 steps, recomputed each frame,
 *        with an "N=24" label.
 */
#include "oled_canvas.h"

#define FIELD_TOP   12
#define FIELD_BOT  100
#define N_PART      24
#define TRAIL_STEPS 6
#define TRAIL_DT    45u             /* ms between trail samples */
#define PART_AMP    7               /* px, particle orbit radius */
#define N_SEEDS     3
#define MARCH_STEPS 24
#define MARCH_STEP  2               /* px per march step */

/* Analytic field sample: fx,fy in [-127,127]. Negative coords wrap mod 32. */
static void field(int x, int y, uint32_t t, int *fx, int *fy) {
    *fx = kso_sin32((uint32_t)(x * 3) + t / 7u);
    *fy = kso_sin32((uint32_t)(y * 3) - t / 11u);
}

/* Short arrow centered on (x,y) along (fx,fy); half = half-length in px. */
static void arrow(kso_canvas_t *c, int x, int y, int fx, int fy, int half) {
    int dx = fx * half / 127;
    int dy = fy * half / 127;
    kso_line(c, x - dx, y - dy, x + dx, y + dy, true);
    kso_px(c, x + dx, y + dy, true);    /* bright head */
    kso_px(c, x - dx, y - dy, true);    /* bright tail */
}

/* Analytic particle position: 6x4 base lattice + two sin32 wobbles. */
static void particle_pos(int i, uint32_t tk, int *px, int *py) {
    int bx = 8 + (i % 6) * 9;
    int by = 20 + (i / 6) * 22;
    *px = bx + kso_sin32(tk / 13u + (uint32_t)i * 7u) * PART_AMP / 127;
    *py = by + kso_sin32(tk / 17u + (uint32_t)i * 11u + 8u) * PART_AMP / 127;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* typing stretches the arrows, clamped so the 8 px grid never floods */
    int half = 2 + (int)s->wpm / 40;
    if (half > 5) half = 5;

    kso_draw_text_centered(c, 32, 2, "FLOW", true);
    for (int y = FIELD_TOP + 2; y <= 94; y += 8) {
        for (int x = 6; x <= 62; x += 8) {
            int fx, fy;
            field(x, y, t, &fx, &fy);
            arrow(c, x, y, fx, fy, half);
        }
    }
    /* 24 particles, each with a 6-step trail sampled at earlier t offsets */
    for (int i = 0; i < N_PART; i++) {
        for (int k = TRAIL_STEPS - 1; k >= 0; k--) {
            int px, py;
            particle_pos(i, t - (uint32_t)k * TRAIL_DT, &px, &py);
            if (k == 0) kso_fill_circle(c, px, py, 1, true);  /* head */
            else kso_px(c, px, py, true);                      /* trail */
        }
    }
    kso_hline(c, 4, 106, 56, true);
    kso_draw_text(c, 4, 112, "PTS", true);
    kso_draw_text(c, 28, 112, "24", true);
    kso_draw_text(c, 4, 120, "WPM", true);
    draw_u32(c, 28, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const int8_t SEED[N_SEEDS][2] = { {6, 20}, {32, 56}, {58, 92} };
    uint32_t t = s->now_ms;

    kso_draw_text_centered(c, 32, 2, "STREAM", true);
    /* denser arrow field than the left half */
    for (int y = FIELD_TOP; y <= FIELD_BOT; y += 6) {
        for (int x = 3; x <= 63; x += 6) {
            int fx, fy;
            field(x, y, t, &fx, &fy);
            arrow(c, x, y, fx, fy, 2);
        }
    }
    /* 3 dotted streamlines: march the analytic field from each seed, bounded */
    for (int i = 0; i < N_SEEDS; i++) {
        int x = SEED[i][0];
        int y = SEED[i][1];
        kso_fill_circle(c, x, y, 1, true);      /* seed marker */
        for (int n = 0; n < MARCH_STEPS; n++) {
            int fx, fy;
            field(x, y, t, &fx, &fy);
            x += fx * MARCH_STEP / 127;
            y += fy * MARCH_STEP / 127;
            if ((n & 1) == 0) kso_px(c, x, y, true);   /* dots, not a solid line */
        }
    }
    kso_hline(c, 4, 106, 56, true);
    kso_draw_text(c, 4, 112, "N=24", true);
    kso_draw_text(c, 34, 112, "L=3", true);
    kso_draw_text(c, 4, 120, "DOTS", true);
    draw_u32(c, 34, 120, (uint32_t)MARCH_STEPS);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
