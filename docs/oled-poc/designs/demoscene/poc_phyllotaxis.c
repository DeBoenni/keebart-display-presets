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
 */
#include "oled_canvas.h"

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
    uint32_t count = 6u + (s->now_ms / 250u) % 50u + grow;   /* <= 79 */
    uint32_t rot = (s->now_ms / 120u) % 360u;
    for (uint32_t n = 1u; n <= count; n++) {
        int x, y;
        seed_pt(n, rot, 380, &x, &y);
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
        kso_px(c, x, y + 1, true);
        kso_px(c, x + 1, y + 1, true);
    }
    kso_fill_circle(c, 32, 60, 2, true);
    kso_draw_text_centered(c, 32, 116, "BLOOM", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t count = 16u + s->wpm;      /* density driven by WPM */
    if (count > 110u) count = 110u;
    uint32_t rot = (s->now_ms / 90u) % 360u;
    int px, py;
    seed_pt(1u, rot, 300, &px, &py);
    for (uint32_t n = 2u; n <= count; n++) {
        int x, y;
        seed_pt(n, rot, 300, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    /* outer ring */
    for (uint32_t d = 0u; d < 360u; d += 4u) {
        kso_px(c, 32 + 30 * cos_d(d) / 127, 60 + 30 * sin_d(d) / 127, true);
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
