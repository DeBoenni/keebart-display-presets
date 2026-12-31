// Animation: balanced
/*
 * PoC 83 — "St. Patrick" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a shamrock — three filled-circle lobes plus a
 * curved stem — whose size pulses with a sine of now_ms, ringed by
 * twinkling hash-seeded sparkles. Right: clover confetti (plus-shaped
 * sprites) falls over a small four-band rainbow arc with POT O GOLD
 * written inside it.
 *
 * Left:  pulsing shamrock, sparkle halo, LUCKY tag.
 * Right: falling clover confetti, rainbow arc (4 rings), POT O GOLD text.
 *
 * Inspired by TurtleAnimations legacy/geometricRainbow_wheel.py (layered
 * rainbow arcs) and legacy/colorburst_sunflower.py (falling confetti).
 */
#include "oled_canvas.h"

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    return n ^ (n >> 16);
}

static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

/* Shamrock: three lobes around (32,50) scaled by the pulse, plus a stem. */
static void shamrock(kso_canvas_t *c, uint32_t t) {
    int s = 100 + kso_sin32(t / 220u) * 40 / 127;     /* 60..140 */
    int cx = 32, cy = 50;
    int r = 9 * s / 100;                             /* 5..12 */
    static const int off[3][2] = {{0, -8}, {-7, 5}, {7, 5}};
    for (int i = 0; i < 3; i++) {
        int lx = cx + off[i][0] * s / 100;
        int ly = cy + off[i][1] * s / 100;
        kso_fill_circle(c, lx, ly, r, true);
    }
    /* curved stem */
    for (int k = 0; k <= 26; k++) {
        int x = cx - (k * k) / 150;
        int y = 56 + k;
        kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    shamrock(c, t);
    /* sparkle halo */
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t h = hash32(i * 13u + 29u);
        int sx = 32 + kso_sin32(h & 31u) * 26 / 127;
        int sy = 50 + kso_sin32((h >> 5) & 31u) * 24 / 127;
        if (kso_sin32(t / 180u + i * 3u) > -40) kso_px(c, sx, sy, true);
    }
    kso_draw_text_centered(c, 32, 104, "LUCKY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* small rainbow: arcs centered below the screen bottom */
    ring(c, 32, 136, 36, true);
    ring(c, 32, 136, 32, true);
    ring(c, 32, 136, 28, true);
    ring(c, 32, 136, 24, true);
    kso_draw_text_centered(c, 32, 114, "POT O GOLD", true);

    /* falling clover confetti: plus-shaped sprites on hashed paths */
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = hash32(i * 11u + 3u);
        uint32_t spd = 40u + (h & 31u);               /* fall speed, never 0 */
        int y = (int)(((h >> 8) % 128u + t / spd) % 128u);
        int x = 4 + (int)(h % 56u) + kso_sin32(t / 500u + (h >> 7)) * 4 / 127;
        kso_px(c, x, y, true);
        kso_px(c, x, y - 1, true);
        kso_px(c, x - 1, y, true);
        kso_px(c, x + 1, y, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
