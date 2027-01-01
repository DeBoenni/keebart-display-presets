// Animation: always
/*
 * PoC 51 — "Harmonograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a damped two-frequency Lissajous pen. Inspired by
 * TurtleAnimations legacy/oscillator.py and legacy/oscillator2.py (a sum of
 * sines under a slow decay envelope), integerized with kso_sin32.
 *
 * Left:  fading pen trail — the recent ~1.2 s of the damped pen path drawn
 *        as a polyline, head dot bright, older segments dimmed by Bayer
 *        dither density.
 * Right: gridded scope view of the same figure — the full 3:2 Lissajous
 *        trace, a travelling dot on the curve and a decay-envelope bar.
 *
 * Motion: the four pen oscillators and the 4500 ms decay envelope are
 * continuous ambient loops and keep their rates (per spec, continuous
 * loops stay linear); every beat timer is quantized to 100 ms. Hero: the
 * pen head + trail (left) / the travelling dot (right). Support: crosshair,
 * grid, envelope bar. The linear amplitude fade is replaced by a true
 * Bayer-dithered density fade along the trail (12 samples x 100 ms).
 * Follow-through: the travelling dot drags a 3-dot dithered comet trail
 * lagging 100/200/300 ms. Anticipation: the dot holds one curve step back
 * for the first 100 ms of each 18.1 s loop before relaunching.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define HG_TRAIL_N 12u      /* trail samples, one per 100 ms frame */

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

/* Damped pen: sum of two sines per axis under a slow envelope. Range +-30/+-36.
 * Oscillator periods are continuous ambient loops (see header). */
static void pen_xy(uint32_t t, int *x, int *y) {
    int s1 = kso_sin32(t / 50u);
    int s2 = kso_sin32(t / 31u + 11u);
    int s3 = kso_sin32(t / 37u + 5u);
    int s4 = kso_sin32(t / 23u + 21u);
    int amp = 70 + 57 * kso_sin32(t / 4500u) / 127;   /* 13..127 envelope */
    *x = amp * (20 * s1 + 10 * s2) / 16129;           /* 16129 = 127*127 */
    *y = amp * (24 * s3 + 12 * s4) / 16129;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int pts[HG_TRAIL_N][2];
    for (uint32_t k = 0; k < HG_TRAIL_N; k++) {
        uint32_t t = s->now_ms - k * 100u;           /* 100 ms quantized */
        int bx, by;
        pen_xy(t, &bx, &by);
        pts[k][0] = 32 + bx;
        pts[k][1] = 62 + by;
    }
    /* Bayer-dithered density fade: newest segment solid, older segments
     * progressively sparser (replaces the old linear amplitude fade). */
    for (uint32_t k = 0; k + 1u < HG_TRAIL_N; k++) {
        int level = 16 - (int)(k + 1u);
        kmo_line_d(c, pts[k][0], pts[k][1], pts[k + 1u][0], pts[k + 1u][1], level);
    }
    kso_fill_circle(c, pts[0][0], pts[0][1], 2, true);   /* head dot */
    /* crosshair behind the trail */
    kso_hline(c, 12, 62, 40, true);
    kso_vline(c, 32, 42, 40, true);
    kso_draw_text_centered(c, 32, 4, "HARMONO", true);
    kso_draw_text_centered(c, 32, 118, "TRAIL", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* gridded plot rect */
    kso_rect(c, 4, 14, 56, 97, true);
    for (int gx = 18; gx <= 46; gx += 14) kso_vline(c, gx, 14, 97, true);
    for (int gy = 28; gy <= 98; gy += 14) kso_hline(c, 4, gy, 56, true);
    /* full 3:2 Lissajous trace */
    for (uint32_t i = 0; i <= 180u; i++) {
        uint32_t d = i * 2u;
        int x = 32 + 26 * kso_sin32(ph_deg(3u * d + 40u)) / 127;
        int y = 62 + 40 * kso_sin32(ph_deg(2u * d)) / 127;
        kso_px(c, x, y, true);
    }
    /* travelling dot on the curve: one curve step per 100 ms frame.
     * Anticipation: holds one step back for the first 100 ms of a loop. */
    uint32_t head = (s->now_ms / 100u) % 181u;
    if (head == 0u) head = 180u;
    /* Follow-through: comet trail lagging 100/200/300 ms, Bayer-faded. */
    static const int trail_level[3] = {10, 6, 3};
    for (int i = 0; i < 3; i++) {
        uint32_t hd = (head + 181u - (uint32_t)(i + 1)) % 181u;
        uint32_t d = hd * 2u;
        int tx = 32 + 26 * kso_sin32(ph_deg(3u * d + 40u)) / 127;
        int ty = 62 + 40 * kso_sin32(ph_deg(2u * d)) / 127;
        kmo_dither_px(c, tx, ty, trail_level[i]);
    }
    uint32_t d = head * 2u;
    int hx = 32 + 26 * kso_sin32(ph_deg(3u * d + 40u)) / 127;
    int hy = 62 + 40 * kso_sin32(ph_deg(2u * d)) / 127;
    kso_fill_circle(c, hx, hy, 2, true);
    /* decay-envelope bar (4500 ms envelope — multiple of 100 ms) */
    int amp = 70 + 57 * kso_sin32(s->now_ms / 4500u) / 127;
    kso_rect(c, 4, 118, 56, 6, true);
    kso_fill_rect(c, 5, 119, amp * 54 / 127, 4, true);
    kso_draw_text_centered(c, 32, 4, "3:2", true);
    kso_draw_text_centered(c, 32, 110, "DECAY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
