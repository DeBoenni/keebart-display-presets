// Animation: balanced
/*
 * PoC 52 — "Lissajous Keys" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: redraws on key events and drifts slowly while typing.
 * Inspired by TurtleAnimations interactive/lissajous_controller.py — the
 * last key seeds a = (seed%7)+2, b = (seed%5)+3, delta = seed%180 and the
 * curve is x = sin(a*i+delta), y = sin(b*i) over i = 0..358 degrees, here
 * via kso_sin32.
 *
 * Left:  the key's curve drawn progressively over time (pen polyline up to a
 *        moving point count, head dot).
 * Right: full ghost curve of all 180 points, a travelling dot, the key
 *        label and the "a:b" ratio readout. Empty last_key falls back to
 *        seed 'a', like the original's default.
 */
#include "oled_canvas.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

static void curve_pt(uint32_t a, uint32_t b, uint32_t d, uint32_t i, int *x, int *y) {
    *x = 32 + 26 * kso_sin32(ph_deg(a * i + d)) / 127;
    *y = 58 + 46 * kso_sin32(ph_deg(b * i)) / 127;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t seed = s->last_key[0] ? (uint32_t)(unsigned char)s->last_key[0] : (uint32_t)'a';
    uint32_t a = seed % 7u + 2u;
    uint32_t b = seed % 5u + 3u;
    uint32_t d = seed % 180u;
    uint32_t n = 6u + (s->now_ms / 30u) % 180u;   /* points drawn so far */
    int px, py;
    curve_pt(a, b, d, 0u, &px, &py);
    for (uint32_t i = 1u; i <= n; i++) {
        int x, y;
        curve_pt(a, b, d, i * 2u, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    kso_fill_circle(c, px, py, 2, true);
    kso_draw_text_centered(c, 32, 116, "DRAW", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t seed = s->last_key[0] ? (uint32_t)(unsigned char)s->last_key[0] : (uint32_t)'a';
    uint32_t a = seed % 7u + 2u;
    uint32_t b = seed % 5u + 3u;
    uint32_t d = seed % 180u;
    /* full ghost curve */
    for (uint32_t i = 0; i < 180u; i++) {
        int x, y;
        curve_pt(a, b, d, i * 2u, &x, &y);
        kso_px(c, x, y, true);
    }
    /* travelling dot */
    uint32_t head = (s->now_ms / 25u) % 180u;
    int hx, hy;
    curve_pt(a, b, d, head * 2u, &hx, &hy);
    kso_fill_circle(c, hx, hy, 2, true);
    /* key label + ratio */
    char ratio[4];
    ratio[0] = (char)('0' + a);
    ratio[1] = ':';
    ratio[2] = (char)('0' + b);
    ratio[3] = '\0';
    kso_draw_text_centered(c, 32, 112, s->last_key[0] ? s->last_key : "-", true);
    kso_draw_text_centered(c, 32, 120, ratio, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
