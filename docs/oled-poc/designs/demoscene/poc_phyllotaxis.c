// Animation: balanced
/*
 * PoC 55 — "Phyllotaxis" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: redraws on key events and drifts slowly while idle.
 * Golden-angle sunflower after TurtleAnimations legacy/sunburst_spiral.py and
 * legacy/colorburst_sunflower.py — seed n sits at r = c*sqrt(n),
 * theta = n*137.508 deg (fixed-point 137508/1000 here).
 *
 * Left:  seed head blooming — the seed count grows with total keypresses and
 *        slowly with time; the whole head rotates with now_ms.
 * Right: arm/spiral view — consecutive seeds connected into a spiral
 *        polyline inside a ring, with the seed density driven by WPM.
 *
 * Motion: all clocks quantized to 100 ms (growth tick 200 ms, rotation one
 * degree-step per frame). Hero: the blooming head (left) / the spiral head
 * dot (right). Support: WPM readout. Texture: the outer ring at Bayer
 * density 8. Newest seeds fade in via Bayer over 5 ticks (eased entrance;
 * the sequential seed order is the stagger). Follow-through: the spiral
 * head dot drags a 3-seed dithered comet trail. Anticipation: every
 * 4000 ms the head inhales — the seed count dips by 2 for 100 ms before
 * resuming its growth (counter-move wind-up).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

static int sin_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg));
}

static int cos_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg + 90u));
}

static int isqrt_u(uint32_t n) {
    int r = 0;
    while ((uint32_t)((r + 1) * (r + 1)) <= n) r++;
    return r;
}

/* Seed n at r = c*sqrt(n)/100 px, angle n*137.508 deg + rot. */
static void seed_pt(uint32_t n, uint32_t rot, int c, int *x, int *y) {
    uint32_t deg = (n * 137508u / 1000u + rot) % 360u;
    int r = c * isqrt_u(n) / 100;
    *x = 32 + r * cos_d(deg) / 127;
    *y = 60 + r * sin_d(deg) / 127;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    uint32_t grow = presses / 3u;
    if (grow > 24u) grow = 24u;
    uint32_t count = 6u + (s->now_ms / 200u) % 50u + grow;   /* <= 79 */
    /* Anticipation: 100 ms inhale (count dips by 2) every 4000 ms. */
    if (s->now_ms % 4000u < 100u && count > 8u) count -= 2u;
    uint32_t rot = (s->now_ms / 100u) % 360u;
    for (uint32_t n = 1u; n <= count; n++) {
        int x, y;
        seed_pt(n, rot, 380, &x, &y);
        /* Newest 5 seeds fade in via Bayer (eased entrance). */
        uint32_t age = count - n;
        if (age < 5u) {
            int level = 4 + (int)age * 3;
            kmo_plot(c, x, y, level);
            kmo_plot(c, x + 1, y, level);
            kmo_plot(c, x, y + 1, level);
            kmo_plot(c, x + 1, y + 1, level);
        } else {
            kso_px(c, x, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y + 1, true);
            kso_px(c, x + 1, y + 1, true);
        }
    }
    kso_fill_circle(c, 32, 60, 2, true);
    kso_draw_text_centered(c, 32, 116, "BLOOM", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t count = 16u + s->wpm;      /* density driven by WPM */
    if (count > 110u) count = 110u;
    uint32_t rot = (s->now_ms / 100u) % 360u;
    int px, py;
    seed_pt(1u, rot, 300, &px, &py);
    for (uint32_t n = 2u; n <= count; n++) {
        int x, y;
        seed_pt(n, rot, 300, &x, &y);
        /* Newest segment fades in via Bayer (eased entrance). */
        if (n + 3u > count) {
            kmo_line_d(c, px, py, x, y, 4 + (int)(n + 3u - count) * 4);
        } else {
            kso_line(c, px, py, x, y, true);
        }
        px = x;
        py = y;
    }
    /* Hero head dot at the newest seed + dithered comet trail (follow-
     * through) on the 3 previous seeds. */
    static const int trail_level[3] = {10, 6, 3};
    for (int i = 0; i < 3; i++) {
        uint32_t n = count - (uint32_t)(i + 1);
        if (n < 1u) break;
        int tx, ty;
        seed_pt(n, rot, 300, &tx, &ty);
        kmo_dither_px(c, tx, ty, trail_level[i]);
    }
    int hx, hy;
    seed_pt(count, rot, 300, &hx, &hy);
    kso_fill_circle(c, hx, hy, 2, true);
    /* outer ring at Bayer density 8 (texture layer) */
    for (uint32_t d = 0u; d < 360u; d += 4u) {
        kmo_dither_px(c, 32 + 30 * cos_d(d) / 127, 60 + 30 * sin_d(d) / 127, 8);
    }
    kso_draw_text_centered(c, 32, 2, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 118, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
