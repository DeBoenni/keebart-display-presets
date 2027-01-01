// Animation: balanced
/*
 * PoC 83 — "St. Patrick" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a shamrock — three filled-circle lobes plus a
 * curved stem — whose size pulses on a deliberate 2 s cycle, ringed by
 * twinkling hash-seeded sparkles. Right: clover confetti (plus-shaped
 * sprites) falls over a small four-band rainbow arc with POT O GOLD
 * written inside it.
 *
 * Left:  pulsing shamrock, sparkle halo, LUCKY tag.
 * Right: falling clover confetti, rainbow arc (4 rings), POT O GOLD text.
 *
 * Inspired by TurtleAnimations legacy/geometricRainbow_wheel.py (layered
 * rainbow arcs) and legacy/colorburst_sunflower.py (falling confetti).
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    shamrock pulse, 2000 ms cycle — 200 ms ease_in_out contraction
 *            (anticipation), 400 ms ease_out expansion, 400 ms ease_in_out
 *            settle, then a 1000 ms hold (rest discipline).
 *   SUPPORT: sparkle halo — each sparkle gets a 100 ms staggered window
 *            (0..400 ms, cap 500 ms) and fades in/out via Bayer dither on
 *            eased ramps instead of a binary toggle.
 *   TEXTURE: clover confetti — gravity-eased fall (ease_in), sine sway arcs,
 *            Bayer-dithered fades at both wrap edges.
 *   Anchor:  rainbow arcs and POT O GOLD hold still (restraint).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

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

/* Pulse scale percent over a 2000 ms cycle: contract (anticipation),
 * expand (ease_out), settle (ease_in_out), then hold at 100. */
static int pulse_pct(uint32_t t) {
    uint32_t ph = t % 2000u;
    if (ph < 200u)
        return 100 - (ease_in_out((int)(ph * 256u / 200u)) * 12) / 256;
    if (ph < 600u)
        return 88 + (ease_out((int)((ph - 200u) * 256u / 400u)) * 24) / 256;
    if (ph < 1000u)
        return 112 - (ease_in_out((int)((ph - 600u) * 256u / 400u)) * 12) / 256;
    return 100;
}

/* Shamrock: three lobes around (32,50) scaled by the eased pulse, plus a stem. */
static void shamrock(kso_canvas_t *c, uint32_t t) {
    int s = pulse_pct(t);                              /* 88..112 */
    int cx = 32, cy = 50;
    int r = 9 * s / 100;                               /* 7..10 */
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
    /* sparkle halo: 100 ms staggered windows, Bayer-dithered eased fades */
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t h = hash32(i * 13u + 29u);
        int sx = 32 + kso_sin32(h & 31u) * 26 / 127;
        int sy = 50 + kso_sin32((h >> 5) & 31u) * 24 / 127;
        uint32_t win = (t + (i % 5u) * 100u) % 1000u;  /* stagger cap 400 ms */
        int level = 0;
        if (win < 200u)
            level = (ease_out((int)(win * 256u / 200u)) * 16) / 256;
        else if (win < 500u)
            level = 16;
        else if (win < 800u)
            level = (ease_in((int)((win - 500u) * 256u / 300u)) * 16) / 256;
        dpx(c, sx, sy, level);
    }
    kso_draw_text_centered(c, 32, 104, "LUCKY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* small rainbow: arcs centered below the screen bottom (static anchor) */
    ring(c, 32, 136, 36, true);
    ring(c, 32, 136, 32, true);
    ring(c, 32, 136, 28, true);
    ring(c, 32, 136, 24, true);
    kso_draw_text_centered(c, 32, 114, "POT O GOLD", true);

    /* falling clover confetti: gravity-eased fall, sine sway arc, and
     * Bayer-dithered fades at both wrap edges */
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = hash32(i * 11u + 3u);
        uint32_t dur = 4000u + (h & 3u) * 1000u;       /* 4000..7000 ms */
        uint32_t ph = (t + (h >> 8) % dur) % dur;
        int prog = ease_in((int)(ph * 256u / dur));    /* gravity accel */
        int y = -4 + (prog * 132) / 256;               /* -4..128 */
        int x = 4 + (int)(h % 56u) + kso_sin32(t / 500u + (h >> 7)) * 4 / 127;
        int level = 16;
        if (y < 6) level = (y + 4) * 2;
        else if (y > 118) level = (128 - y) * 2;
        if (level > 16) level = 16;
        if (level < 0) level = 0;
        dpx(c, x, y, level);
        dpx(c, x, y - 1, level);
        dpx(c, x - 1, y, level);
        dpx(c, x + 1, y, level);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
