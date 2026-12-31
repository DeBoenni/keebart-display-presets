// Animation: always
/*
 * PoC 51 — "Harmonograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a damped two-frequency Lissajous pen. Inspired by
 * TurtleAnimations legacy/oscillator.py and legacy/oscillator2.py (a sum of
 * sines under a slow decay envelope), integerized with kso_sin32.
 *
 * Left:  fading pen trail — the recent ~1.1 s of the damped pen path drawn as
 *        a polyline, head dot bright, older points dimmed by a linear fade.
 * Right: gridded scope view of the same figure — the full 3:2 Lissajous
 *        trace, a travelling dot on the curve and a decay-envelope bar.
 */
#include "oled_canvas.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

/* Damped pen: sum of two sines per axis under a slow envelope. Range +-30/+-36. */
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
    int headx = 32, heady = 62;
    int prevx = 32, prevy = 62;
    for (uint32_t k = 0; k <= 72u; k++) {
        uint32_t t = s->now_ms - k * 16u;            /* wrap-safe */
        int f = 127 - (int)(k * 2u);                  /* linear fade */
        if (f < 20) f = 20;
        int bx, by;
        pen_xy(t, &bx, &by);
        int x = 32 + bx * f / 127;
        int y = 62 + by * f / 127;
        if (k == 0u) { headx = x; heady = y; }
        else kso_line(c, prevx, prevy, x, y, true);
        prevx = x;
        prevy = y;
    }
    kso_fill_circle(c, headx, heady, 2, true);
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
    /* travelling dot on the curve */
    uint32_t head = (s->now_ms / 25u) % 181u;
    uint32_t d = head * 2u;
    int hx = 32 + 26 * kso_sin32(ph_deg(3u * d + 40u)) / 127;
    int hy = 62 + 40 * kso_sin32(ph_deg(2u * d)) / 127;
    kso_fill_circle(c, hx, hy, 2, true);
    /* decay-envelope bar */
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
