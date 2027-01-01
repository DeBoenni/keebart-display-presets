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
 *
 * Motion: the wave clock is quantized to 100 ms (one phase step per frame).
 * Hero: the pulsing diamonds. Support: phase readout. Texture: the sine
 * strip, which drags a Bayer-dithered ghost of its previous frame
 * (follow-through). Anticipation: as the wave starts lifting a cell
 * (pulse crosses zero upward), the diamond dips 1 px smaller for that
 * frame before growing. Follow-through: the vertical bob lags the size
 * pulse by one 100 ms frame, so cells settle instead of moving in lockstep.
 * Spatial stagger: per-cell phase offsets row*3+col*5 (left) / row*5+col*3
 * (right) — the travelling wave is the stagger rhythm.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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
    uint32_t t = s->now_ms / 100u;               /* quantized wave clock */
    kso_draw_text_centered(c, 32, 2, "ISO 7X7", true);
    for (int row = 0; row < 7; row++) {
        for (int col = 0; col < 7; col++) {
            int wx = (col - 3) * 9 + (row % 2) * 4;
            int wy = (row - 3) * 6;
            uint32_t off = (uint32_t)(row * 3 + col * 5);
            int pulse = kso_sin32(t + off);
            int pulse_prev = kso_sin32(t - 1u + off);
            int size = 4 + pulse / 40;      /* 1..7 */
            /* Anticipation: counter-dip 1 px as the wave starts lifting. */
            if (pulse > 0 && pulse_prev <= 0 && size > 1) size--;
            /* Follow-through: bob lags the size pulse by one frame. */
            int bob = pulse_prev / 64;          /* -1..1 */
            draw_diamond(c, 32 + wx, 66 + wy + bob, size);
        }
    }
    kso_draw_text_centered(c, 32, 118, "WAVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 100u;               /* quantized wave clock */
    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 5; col++) {
            int wx = (col - 2) * 12 + (row % 2) * 6;
            int wy = (row - 2) * 9;
            uint32_t off = (uint32_t)(row * 5 + col * 3);
            int pulse = kso_sin32(t + off);
            int pulse_prev = kso_sin32(t - 1u + off);
            int size = 6 + pulse / 32;    /* 2..9 */
            if (pulse > 0 && pulse_prev <= 0 && size > 1) size--;
            int bob = pulse_prev / 48;          /* -2..2, one frame behind */
            draw_diamond(c, 32 + wx, 54 + wy + bob, size);
        }
    }
    /* wave phase readout: sine strip + numeric phase; the strip drags a
     * Bayer-dithered ghost of its previous frame (follow-through). */
    for (int x = 0; x < 64; x++) {
        int y = 102 + kso_sin32(t + (uint32_t)x * 2u) / 32;
        kso_px(c, x, y, true);
        int gy = 102 + kso_sin32(t - 1u + (uint32_t)x * 2u) / 32;
        kmo_dither_px(c, x, gy, 5);
    }
    kso_draw_text(c, 2, 112, "PH", true);
    draw_u32(c, 20, 112, t % 32u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
