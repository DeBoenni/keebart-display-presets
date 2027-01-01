// Animation: always
/*
 * PoC 67 — "Dancer" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the crazy dancing shrinking triangle, in fixed point. Each
 * step walks fd(c) then lt(phi) with c scaled by 0.793 and phi ≈ 9.06 deg,
 * drawing a shrinking rotated triangle per step — a convergent spiral that
 * loops every 96 steps. Inspired by TurtleAnimations
 * legacy/crazy_dancing_animation.py (compound shrinking triangle with
 * f = 0.793402, phi = 9.064678 deg, dancing via fd(c) / lt(phi)).
 *
 * Left:  the spiral trail of the last 14 steps, starting heading up.
 * Right: same spiral with a half-turn phase offset plus the step counter.
 *
 * Motion: steps quantized to 200 ms. Hero: the dancer dot and its newest
 * triangle. Support: the spiral trail — the newest triangle fades in over
 * 100 ms via Bayer dither, older trail triangles fade by age (dithered
 * density), and a ghost of the previous dot follows through for 100 ms
 * after each step. Anticipation: during the second 100 ms of each step
 * interval the dot pulls 1 px back along its heading before the next
 * step lands. Texture: the oldest trail triangles (restraint: nothing
 * else moves).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define DA_STEP_MS 200u
#define DA_CYCLE 96u
#define DA_WINDOW 14u
#define DA_PHI256 206u   /* 9.06 deg in 1/256 of an 11.25-deg phase unit */
#define DA_SCALE 793     /* 0.793 in 1/1000 */

/* One dance step: move along heading, then turn, then shrink the stride. */
static void dancer_step(int *x256, int *y256, uint32_t *h256, int *c256) {
    uint32_t ph = (*h256 >> 8) & 31u;
    *x256 += kso_sin32(ph) * *c256 / 127;
    *y256 += kso_sin32(ph + 24u) * *c256 / 127;   /* -cos: heading 0 = up */
    *h256 += DA_PHI256;
    *c256 = *c256 * DA_SCALE / 1000;
    if (*c256 < 3 * 256) *c256 = 3 * 256;   /* keep dancing at the rest point */
}

/* Triangle outline at (x256, y256), rotated to ph, side s256.
 * level 16 = solid; lower = Bayer-dithered (fade-in / aged trail). */
static void draw_tri(kso_canvas_t *c, int x256, int y256, uint32_t ph, int s256, int level) {
    if (s256 < 2 * 256) s256 = 2 * 256;
    int vx[3], vy[3];
    for (int k = 0; k < 3; k++) {
        uint32_t p = ph + (k == 0 ? 0u : (k == 1 ? 11u : 21u));  /* ~120/240 deg */
        vx[k] = x256 + kso_sin32(p) * s256 / 127;
        vy[k] = y256 + kso_sin32(p + 24u) * s256 / 127;
    }
    kmo_line_d(c, vx[0] >> 8, vy[0] >> 8, vx[1] >> 8, vy[1] >> 8, level);
    kmo_line_d(c, vx[1] >> 8, vy[1] >> 8, vx[2] >> 8, vy[2] >> 8, level);
    kmo_line_d(c, vx[2] >> 8, vy[2] >> 8, vx[0] >> 8, vy[0] >> 8, level);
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

static void render_dancer(kso_canvas_t *c, const kso_state_t *s, uint32_t h0, bool show_count) {
    uint32_t phase = s->now_ms % DA_STEP_MS;
    uint32_t k_now = (s->now_ms / DA_STEP_MS) % DA_CYCLE;
    int x256 = 32 * 256, y256 = 70 * 256;
    uint32_t h256 = h0;
    int c256 = 6 * 256;
    int gx = x256, gy = y256;   /* dot position before the newest step */

    for (uint32_t i = 0u; i <= k_now; i++) {
        uint32_t age = k_now - i;
        if (age < DA_WINDOW) {
            /* Newest triangle fades in over 100 ms; the newest 5 steps
             * stay solid; older trail fades by age via Bayer dither. */
            int level = 16;
            if (age == 0u && phase < 100u) level = 2 + (int)(phase * 14u / 100u);
            else if (age >= 5u) {
                level = 16 - (int)(age - 4u) * 2;
                if (level < 3) level = 3;
            }
            draw_tri(c, x256, y256, (h256 >> 8) & 31u, c256, level);
        }
        if (i == k_now) { gx = x256; gy = y256; }
        dancer_step(&x256, &y256, &h256, &c256);
    }

    /* Follow-through: ghost of the previous dot settles for 100 ms. */
    if (phase < 100u && k_now > 0u) {
        int gl = 10 - (int)(phase * 6u / 100u);
        kmo_dither_px(c, gx >> 8, gy >> 8, gl);
    }

    /* Hero dot; anticipation: pull 1 px back along the heading during the
     * second half of the step interval, before the next step lands. */
    int tx = x256 >> 8, ty = y256 >> 8;
    if (phase >= 100u) {
        uint32_t ph = (h256 >> 8) & 31u;
        int dx = kso_sin32(ph);
        int dy = kso_sin32(ph + 24u);
        if (dx > 0) tx--; else if (dx < 0) tx++;
        if (dy > 0) ty--; else if (dy < 0) ty++;
    }
    kso_fill_circle(c, tx, ty, 2, true);   /* dancer at rest point */

    if (show_count) {
        kso_draw_text_centered(c, 32, 2, "STEP", true);
        draw_u32(c, 24, 116, k_now);
    } else {
        kso_draw_text_centered(c, 32, 2, "DANCER", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_dancer(c, s, 0u, false);
    else render_dancer(c, s, 16u * 256u, true);   /* half-turn phase offset */
}
