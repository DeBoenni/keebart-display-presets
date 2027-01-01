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
 *
 * Motion: the particle orbits are dual-sine arcs by construction (organic
 *   paths, no straight lines), and the field clocks (t/7, t/11, t/13, t/17)
 *   are ambient drift rates inside the continuous loop. The HERO particles
 *   get a choreographed 4 s pulse: each particle's head swells 1->2 px with
 *   an ease-out attack and ease-in release, staggered 100 ms apart across
 *   the group (capped at 400 ms), with a 1 px anticipation dip during the
 *   100 ms before its pulse. Trails ghost-fade through the Bayer matrix by
 *   age (TEXTURE + follow-through), sampled one 100 ms frame apart.
 *   SUPPORT: arrows breathe +/-1 px on a 16 s sine; streamlines fade along
 *   their length through Bayer. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define FIELD_TOP   12
#define FIELD_BOT  100
#define N_PART      24
#define TRAIL_STEPS 6
#define TRAIL_DT    100u            /* ms between trail samples (1 frame) */
#define PART_AMP    7               /* px, particle orbit radius */
#define N_SEEDS     3
#define MARCH_STEPS 24
#define MARCH_STEP  2               /* px per march step */
#define PULSE_MS    4000u           /* group pulse cycle */
#define PULSE_LEN   400u            /* per-particle pulse duration */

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

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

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

/* Pulse envelope for particle i at cycle time cyc: ease-out attack over
 * 200 ms, ease-in release over 200 ms; staggered 100 ms apart per group
 * slot (i % 5), capped at 400 ms total. Returns 0..256. */
static int pulse_env(int i, uint32_t cyc) {
    uint32_t start = (uint32_t)(i % 5) * 100u;
    if (cyc < start || cyc >= start + PULSE_LEN) return 0;
    uint32_t prog = cyc - start;
    if (prog < 200u) return ease_out((int)(prog * 256u / 200u));
    return 256 - ease_in((int)((prog - 200u) * 256u / 200u));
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
    uint32_t cyc = t % PULSE_MS;

    /* typing stretches the arrows, clamped so the 8 px grid never floods */
    int half = 2 + (int)s->wpm / 40;
    if (half > 5) half = 5;

    kso_draw_text_centered(c, 32, 2, "FLOW", true);
    for (int y = FIELD_TOP + 2; y <= 94; y += 8) {
        for (int x = 6; x <= 62; x += 8) {
            int fx, fy;
            field(x, y, t, &fx, &fy);
            /* SUPPORT: arrows breathe +/-1 px on a 16 s sine (TEXTURE) */
            int breath = (kso_sin32(t / 500u + (uint32_t)(x * 3 + y * 5)) + 127) / 254;
            arrow(c, x, y, fx, fy, half + breath);
        }
    }
    /* 24 particles, each with a 6-step trail sampled one 100 ms frame
     * apart; trails ghost-fade through Bayer by age (follow-through) */
    for (int i = 0; i < N_PART; i++) {
        for (int k = TRAIL_STEPS - 1; k >= 0; k--) {
            int px, py;
            particle_pos(i, t - (uint32_t)k * TRAIL_DT, &px, &py);
            if (k == 0) {
                /* HERO head: staggered pulse swell; anticipation dip 1 px
                 * during the 100 ms before this particle's pulse */
                uint32_t start = (uint32_t)(i % 5) * 100u;
                if (cyc + 100u >= start && cyc < start) py += 1;
                int env = pulse_env(i, cyc);
                int r = 1 + (env + 128) / 256;
                kso_fill_circle(c, px, py, r, true);
            } else {
                px_fade(c, px, py, 16 - k * 2);   /* 14,12,10,8,6 */
            }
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
    /* 3 dotted streamlines: march the analytic field from each seed, bounded.
     * Dots fade along the march through Bayer (follow-through along the
     * streamline); seed markers breathe (TEXTURE). */
    for (int i = 0; i < N_SEEDS; i++) {
        int x = SEED[i][0];
        int y = SEED[i][1];
        int slevel = 10 + (kso_sin32(t / 200u + (uint32_t)i * 8u) * 4) / 127;
        px_fade(c, x, y, slevel);
        px_fade(c, x + 1, y, slevel);
        px_fade(c, x, y + 1, slevel);
        for (int n = 0; n < MARCH_STEPS; n++) {
            int fx, fy;
            field(x, y, t, &fx, &fy);
            x += fx * MARCH_STEP / 127;
            y += fy * MARCH_STEP / 127;
            if ((n & 1) == 0) px_fade(c, x, y, 16 - n / 3);  /* 16..8 */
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
