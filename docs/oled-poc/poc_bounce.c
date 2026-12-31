// Animation: always
/*
 * PoC 2 — "Bounce" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps: the firmware redraws continuously while awake.
 * A ball bounces around the left screen; its speed and the right screen's
 * equalizer both react to typing (wpm + time since last keypress).
 */
#include "oled_canvas.h"

/* Ball physics in 1/64th-pixel fixed point so motion is smooth at 10 fps. */
#define SCALE 64
#define GRAVITY (SCALE * 2 / 10)   /* px/s^2 in fixed point, scaled below */

static void render_ball(kso_canvas_t *c, const kso_state_t *s) {
    /* Speed target grows with WPM: 20..140 px/s */
    uint32_t speed = 20u + (uint32_t)s->wpm * 2u;
    if (speed > 140u) speed = 140u;

    /* Position from now_ms so the animation is deterministic and stateless. */
    uint32_t period = 3u + (140u - speed) / 20u;    /* bounce period shrinks with speed */
    uint32_t ph = s->now_ms % (period * 1000u);

    /* Horizontal: ping-pong across 0..(64-2r-1) */
    int r = 5;
    uint32_t span_x = KSO_WIDTH - 2u * (uint32_t)r - 1u;
    uint32_t tx = (ph * speed / 1000u) % (2u * span_x);
    int bx = (int)(tx < span_x ? tx : 2u * span_x - tx) + r;

    /* Vertical: parabolic bounce, apex at y=8, floor at y=118 */
    uint32_t apex = 8u, floor_y = 118u;
    uint32_t h = floor_y - apex;
    /* normalized position in half-cycle: 0..1000 */
    uint32_t u = (ph % (period * 500u)) * 1000u / (period * 500u);
    /* parabola: y = floor - 4h*u*(1-u)/1000 ... compute in integers */
    int by = (int)floor_y - (int)(4u * h * u * (1000u - u) / (1000u * 1000u));
    if (by < (int)apex) by = (int)apex;

    /* Fading trail: ghosts at earlier times */
    for (int k = 3; k >= 1; k--) {
        uint32_t past = s->now_ms - (uint32_t)k * 120u;
        uint32_t pp = past % (period * 1000u);
        uint32_t tx2 = (pp * speed / 1000u) % (2u * span_x);
        int gx = (int)(tx2 < span_x ? tx2 : 2u * span_x - tx2) + r;
        uint32_t u2 = (pp % (period * 500u)) * 1000u / (period * 500u);
        int gy = (int)floor_y - (int)(4u * h * u2 * (1000u - u2) / (1000u * 1000u));
        if (gy < (int)apex) gy = (int)apex;
        kso_px(c, gx, gy, true);
        kso_px(c, gx + 1, gy, true);
        kso_px(c, gx, gy + 1, true);
    }

    kso_fill_circle(c, bx, by, r, true);
    /* highlight */
    kso_px(c, bx - 1, by - 2, false);
    kso_px(c, bx - 2, by - 1, false);

    /* frame border + speed readout */
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 1, n, false);
}

static void render_eq(kso_canvas_t *c, const kso_state_t *s) {
    /* 8 bars, heights driven by a travelling wave + typing energy */
    uint32_t energy = 0;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        energy = since < 3000u ? (3000u - since) / 500u : 0u;  /* 0..6 */
    }
    for (int i = 0; i < 8; i++) {
        uint32_t phase = s->now_ms / 90u + (uint32_t)i * 4u;
        int wave = kso_sin32(phase) * 20 / 127;             /* -20..20 */
        int h = 14 + wave / 2 + (int)(energy * (uint32_t)((i % 3) + 1));
        if (h > 100) h = 100;
        if (h < 4) h = 4;
        int x = 3 + i * 8;
        kso_fill_rect(c, x, 120 - h, 5, h, true);
    }
    kso_hline(c, 0, 121, 64, true);

    kso_draw_text_centered(c, 32, 2, "ENERGY", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 110, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_ball(c, s);
    else render_eq(c, s);
}
