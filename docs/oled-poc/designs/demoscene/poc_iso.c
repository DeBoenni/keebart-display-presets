// Animation: always
/*
 * PoC 73 — "Iso Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. Pulsing isometric diamond grid after TurtleAnimations
 * projections/viewport.py: a staggered lattice where every diamond's size
 * and vertical offset pulse with a travelling sine wave clocked by now_ms.
 *
 * Left:  7x7 grid of small diamonds; per-cell wave phase = row*3 + col*5.
 * Right: 5x5 grid of bigger diamonds plus a numeric wave-phase readout and a
 *        live sine strip along the bottom.
 */
#include "oled_canvas.h"

static void draw_diamond(kso_canvas_t *c, int cx, int cy, int s) {
    if (s < 1) s = 1;
    kso_line(c, cx, cy - s, cx + s, cy, true);
    kso_line(c, cx + s, cy, cx, cy + s, true);
    kso_line(c, cx, cy + s, cx - s, cy, true);
    kso_line(c, cx - s, cy, cx, cy - s, true);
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 70u;
    kso_draw_text_centered(c, 32, 2, "ISO 7X7", true);
    for (int row = 0; row < 7; row++) {
        for (int col = 0; col < 7; col++) {
            int wx = (col - 3) * 9 + (row % 2) * 4;
            int wy = (row - 3) * 6;
            int pulse = kso_sin32(t + (uint32_t)(row * 3 + col * 5));
            int size = 4 + pulse / 40;      /* 1..7 */
            int bob = pulse / 64;          /* -1..1 */
            draw_diamond(c, 32 + wx, 66 + wy + bob, size);
        }
    }
    kso_draw_text_centered(c, 32, 118, "WAVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 70u;
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 5; col++) {
            int wx = (col - 2) * 12 + (row % 2) * 6;
            int wy = (row - 2) * 9;
            int pulse = kso_sin32(t + (uint32_t)(row * 5 + col * 3));
            int size = 6 + pulse / 32;    /* 2..9 */
            int bob = pulse / 48;          /* -2..2 */
            draw_diamond(c, 32 + wx, 54 + wy + bob, size);
        }
    }
    /* wave phase readout: sine strip + numeric phase */
    for (int x = 0; x < 64; x++) {
        int y = 102 + kso_sin32(t + (uint32_t)x * 2u) / 32;
        kso_px(c, x, y, true);
    }
    kso_draw_text(c, 2, 112, "PH", true);
    draw_u32(c, 20, 112, t % 32u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
