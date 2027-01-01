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
 *
 * Motion: all beat timers quantized to 100 ms (3 new points per frame on
 * the left, one curve step per frame on the right). Hero: the pen head
 * (left) / the travelling dot (right). Support: key label, ratio readout.
 * Texture: the ghost curve, now drawn at Bayer density 6 so the hero dot
 * and its trail stand out. The newest 3 pen segments fade in via Bayer
 * (eased entrance). Follow-through: the travelling dot drags a 3-dot
 * dithered comet trail lagging 100/200/300 ms, and the key label pops
 * with ease-out-back for 200 ms after each keypress. Anticipation: the
 * dot holds one curve step back for the first 100 ms of each 18 s loop.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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
    uint32_t n = 6u + ((s->now_ms / 100u) * 3u) % 180u;   /* points drawn so far */
    int px, py;
    curve_pt(a, b, d, 0u, &px, &py);
    for (uint32_t i = 1u; i <= n; i++) {
        int x, y;
        curve_pt(a, b, d, i * 2u, &x, &y);
        /* Newest 3 segments fade in via Bayer (eased entrance). */
        uint32_t age = n - i;
        int level = age >= 3u ? 16 : 4 + (int)age * 4;
        if (level >= 16) kso_line(c, px, py, x, y, true);
        else kmo_line_d(c, px, py, x, y, level);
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
    /* full ghost curve at Bayer density 6 (texture layer) */
    for (uint32_t i = 0; i < 180u; i++) {
        int x, y;
        curve_pt(a, b, d, i * 2u, &x, &y);
        kmo_dither_px(c, x, y, 6);
    }
    /* travelling dot: one curve step per 100 ms frame.
     * Anticipation: holds one step back for the first 100 ms of a loop. */
    uint32_t head = (s->now_ms / 100u) % 180u;
    if (head == 0u) head = 179u;
    /* Follow-through: comet trail lagging 100/200/300 ms, Bayer-faded. */
    static const int trail_level[3] = {10, 6, 3};
    for (int i = 0; i < 3; i++) {
        uint32_t hd = (head + 180u - (uint32_t)(i + 1)) % 180u;
        int tx, ty;
        curve_pt(a, b, d, hd * 2u, &tx, &ty);
        kmo_dither_px(c, tx, ty, trail_level[i]);
    }
    int hx, hy;
    curve_pt(a, b, d, head * 2u, &hx, &hy);
    kso_fill_circle(c, hx, hy, 2, true);
    /* key label + ratio; the label pops with ease-out-back for 200 ms
     * after each keypress (follow-through). */
    int pop = 0;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 200u) {
            pop = (1000 - kmo_ease_out_back(since, 200u)) * 2 / 1000;
            if (pop < 0) pop = 0;
        }
    }
    char ratio[4];
    ratio[0] = (char)('0' + a);
    ratio[1] = ':';
    ratio[2] = (char)('0' + b);
    ratio[3] = '\0';
    kso_draw_text_centered(c, 32, 112 + pop, s->last_key[0] ? s->last_key : "-", true);
    kso_draw_text_centered(c, 32, 120, ratio, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
