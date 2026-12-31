// Animation: balanced
/*
 * PoC 8 — "Fireflies at Dusk" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the whole swarm is a pure function of now_ms. Every firefly
 * rests on a hash-seeded base point and drifts on two independent sine
 * waves, while a third sine blinks its glow. Recent typing
 * (now_ms - last_press_ms, wrap-safe) raises both the visible count and the
 * glow, so the dusk field wakes up while you type and settles back to a
 * sparse idle shimmer.
 *
 * Left:  horizon line at y=96 with grass tufts, a moon, twinkling stars and
 *        up to 20 fireflies drifting above the meadow.
 * Right: big firefly counter, last-key chip, a GLOW meter and six small
 *        fireflies wandering along the bottom.
 *
 * Inspired by TurtleAnimations physics/particles.py (drifting glow
 * particles) and legacy/aurora_dots.py (hashed twinkling dots on a dark sky).
 */
#include "oled_canvas.h"

#define FF_MAX 20
#define FF_HORIZON 96

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    return n ^ (n >> 16);
}

/* Big 3x-scaled three-digit number; caller clamps v to 0..999. */
static void draw_big3(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

/* Circle outline by column: two points per column, no square roots. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

/* Recent-typing energy 0..8: full right after a press, gone after 4 s. */
static uint32_t ff_energy(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0u;
    uint32_t since = s->now_ms - s->last_press_ms;   /* wrap-safe */
    if (since >= 4000u) return 0u;
    return (4000u - since) / 500u;                   /* 8..0 */
}

static int ff_count(uint32_t energy) {
    int n = 12 + (int)energy;                        /* 12..20 */
    return n > FF_MAX ? FF_MAX : n;
}

/* Hash-seeded Lissajous drift for firefly i at time t, inside ybase..+yspan. */
static void ff_pos(uint32_t t, uint32_t i, int ybase, int yspan, int *ox, int *oy) {
    uint32_t h = hash32(i * 7u + 13u);
    int bx = 4 + (int)(h % 56u);                     /* 4..59 */
    int by = ybase + (int)((h >> 8) % (uint32_t)yspan);
    uint32_t px = 400u + (h & 0xFFu) * 3u;           /* 400..1165 ms, never 0 */
    uint32_t py = 500u + ((h >> 16) & 0xFFu) * 3u;   /* 500..1265 ms, never 0 */
    int ax = 4 + (int)((h >> 3) & 7u);
    int ay = 3 + (int)((h >> 11) & 7u);
    *ox = bx + kso_sin32(t / px + (h >> 5)) * ax / 127;
    *oy = by + kso_sin32(t / py + (h >> 21) + i * 3u) * ay / 127;
}

/* Core pixel always lit; the glow grows while the blink sine is high. */
static void ff_draw(kso_canvas_t *c, uint32_t t, uint32_t i, int x, int y, uint32_t energy) {
    uint32_t h = hash32(i * 3u + 1u);
    uint32_t bp = 90u + (h & 0x7Fu);                 /* blink period, never 0 */
    int blink = kso_sin32(t / bp + (h >> 8));
    bool bright = energy >= 4u;
    kso_px(c, x, y, true);
    if (blink > 20 || bright) {
        kso_px(c, x - 1, y, true);
        kso_px(c, x + 1, y, true);
        kso_px(c, x, y - 1, true);
        kso_px(c, x, y + 1, true);
    }
    if (blink > 80) {
        kso_px(c, x - 1, y - 1, true);
        kso_px(c, x + 1, y - 1, true);
        kso_px(c, x - 1, y + 1, true);
        kso_px(c, x + 1, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t energy = ff_energy(s);

    /* moon + twinkling stars */
    ring(c, 53, 16, 5, true);
    kso_px(c, 51, 14, false);
    kso_px(c, 52, 15, false);
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = hash32(i * 31u + 5u);
        int sx = (int)(h % 64u);
        int sy = (int)((h >> 8) % 78u);             /* above the horizon */
        if (kso_sin32(t / 300u + i * 9u) > -60) kso_px(c, sx, sy, true);
    }

    /* horizon + grass */
    kso_hline(c, 0, FF_HORIZON, 64, true);
    for (uint32_t g = 0; g < 9u; g++) {
        uint32_t h = hash32(g * 17u + 3u);
        int gx = 2 + (int)(h % 60u);
        kso_vline(c, gx, FF_HORIZON + 1, 2 + (int)((h >> 4) % 3u), true);
    }

    /* the swarm */
    int n = ff_count(energy);
    for (int i = 0; i < n; i++) {
        int x, y;
        ff_pos(t, (uint32_t)i, 8, 82, &x, &y);
        ff_draw(c, t, (uint32_t)i, x, y, energy);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t energy = ff_energy(s);
    int n = ff_count(energy);

    kso_draw_text_centered(c, 32, 4, "FLIES", true);
    draw_big3(c, 32, 16, (uint32_t)n);

    /* last-key chip */
    kso_rect(c, 6, 46, 52, 16, true);
    if (s->last_key[0]) kso_draw_text_centered(c, 32, 51, s->last_key, true);
    else kso_draw_text_centered(c, 32, 51, "IDLE", true);

    /* glow meter */
    kso_draw_text(c, 6, 70, "GLOW", true);
    kso_rect(c, 6, 80, 52, 9, true);
    kso_fill_rect(c, 8, 82, (int)energy * 6, 5, true);   /* 0..48 px */

    /* six small fireflies along the bottom */
    for (uint32_t i = 0; i < 6u; i++) {
        int x, y;
        ff_pos(t, i + 40u, 100, 24, &x, &y);
        ff_draw(c, t, i + 40u, x, y, energy);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
