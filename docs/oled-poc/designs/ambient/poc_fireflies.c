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
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: typing energy decays on an ease_out curve (fast initial drop,
 *     gentle 4s tail) so the field settles softly instead of stepping down.
 *   Layers: HERO = the swarm wake-up (eased energy + staggered appearances);
 *     SUPPORT = the GLOW meter and counter (telemetry, linear on purpose);
 *     TEXTURE = the drifting fireflies (Lissajous sines), stars and moon.
 *   Fades: glow is now a Bayer-dithered density fade driven by the blink
 *     sine (soft pulse, not a binary blink); fireflies past the idle count
 *     fade in at reduced dither density instead of popping into existence.
 *   Timing: drift periods quantized to 100ms steps (400..1900 / 500..2000ms),
 *     blink periods 100..1600ms, energy window 4000ms.
 */
#include "oled_canvas.h"

#define FF_MAX 20
#define FF_HORIZON 96

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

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

/* Recent-typing energy 0..8: full right after a press, then an ease_out
 * decay (fast initial drop, gentle 4s tail) so the field settles softly. */
static uint32_t ff_energy(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0u;
    uint32_t since = s->now_ms - s->last_press_ms;   /* wrap-safe */
    if (since >= 4000u) return 0u;
    int p = (int)(since * 256u / 4000u);
    return (uint32_t)(8 * (256 - ease_out(p)) / 256);   /* 8..0 eased */
}

static int ff_count(uint32_t energy) {
    int n = 12 + (int)energy;                        /* 12..20 */
    return n > FF_MAX ? FF_MAX : n;
}

/* Hash-seeded Lissajous drift for firefly i at time t, inside ybase..+yspan.
 * Periods are quantized to 100ms steps. */
static void ff_pos(uint32_t t, uint32_t i, int ybase, int yspan, int *ox, int *oy) {
    uint32_t h = hash32(i * 7u + 13u);
    int bx = 4 + (int)(h % 56u);                     /* 4..59 */
    int by = ybase + (int)((h >> 8) % (uint32_t)yspan);
    uint32_t px = 400u + (h & 0xFu) * 100u;          /* 400..1900 ms */
    uint32_t py = 500u + ((h >> 16) & 0xFu) * 100u;  /* 500..2000 ms */
    int ax = 4 + (int)((h >> 3) & 7u);
    int ay = 3 + (int)((h >> 11) & 7u);
    *ox = bx + kso_sin32(t / px + (h >> 5)) * ax / 127;
    *oy = by + kso_sin32(t / py + (h >> 21) + i * 3u) * ay / 127;
}

/* Firefly with a Bayer-dithered glow: brightness is a density fade driven by
 * the blink sine, so the pulse is soft instead of binary. `vis` (0..16) caps
 * the glow for fireflies that are still fading into the swarm. */
static void ff_draw(kso_canvas_t *c, uint32_t t, uint32_t i, int x, int y,
                    uint32_t energy, int vis) {
    uint32_t h = hash32(i * 3u + 1u);
    uint32_t bp = 100u + (h & 0xFu) * 100u;           /* 100..1600ms */
    int blink = kso_sin32(t / bp + (h >> 8));
    int level = (blink + 127) * 8 / 127;               /* 0..16 */
    if (energy >= 4u && level < 12) level = 12;       /* typing keeps them lit */
    if (level > vis) level = vis;
    int core = level < 4 ? 4 : level;                  /* core never fully off */
    if (bayer_on(x, y, core)) kso_px(c, x, y, true);
    if (level >= 8) {
        if (bayer_on(x - 1, y, level)) kso_px(c, x - 1, y, true);
        if (bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
        if (bayer_on(x, y - 1, level)) kso_px(c, x, y - 1, true);
        if (bayer_on(x, y + 1, level)) kso_px(c, x, y + 1, true);
    }
    if (level >= 14) {
        if (bayer_on(x - 1, y - 1, level)) kso_px(c, x - 1, y - 1, true);
        if (bayer_on(x + 1, y - 1, level)) kso_px(c, x + 1, y - 1, true);
        if (bayer_on(x - 1, y + 1, level)) kso_px(c, x - 1, y + 1, true);
        if (bayer_on(x + 1, y + 1, level)) kso_px(c, x + 1, y + 1, true);
    }
}

/* Visibility level for swarm slot i: the idle dozen are full strength;
 * extra fireflies fade in at reduced dither density as energy rises. */
static int ff_vis(uint32_t energy, int i) {
    if (i < 12) return 16;
    int vis = 4 + ((int)energy - (i - 12)) * 4;
    if (vis > 16) vis = 16;
    if (vis < 0) vis = 0;
    return vis;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t energy = ff_energy(s);

    /* moon + twinkling stars (Bayer-dithered twinkle) */
    ring(c, 53, 16, 5, true);
    kso_px(c, 51, 14, false);
    kso_px(c, 52, 15, false);
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = hash32(i * 31u + 5u);
        int sx = (int)(h % 64u);
        int sy = (int)((h >> 8) % 78u);             /* above the horizon */
        int level = 8 + kso_sin32(t / 300u + i * 9u) * 8 / 127;
        if (bayer_on(sx, sy, level)) kso_px(c, sx, sy, true);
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
        ff_draw(c, t, (uint32_t)i, x, y, energy, ff_vis(energy, i));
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

    /* glow meter (telemetry: linear on purpose) */
    kso_draw_text(c, 6, 70, "GLOW", true);
    kso_rect(c, 6, 80, 52, 9, true);
    kso_fill_rect(c, 8, 82, (int)energy * 6, 5, true);   /* 0..48 px */

    /* six small fireflies along the bottom */
    for (uint32_t i = 0; i < 6u; i++) {
        int x, y;
        ff_pos(t, i + 40u, 100, 24, &x, &y);
        ff_draw(c, t, i + 40u, x, y, energy, 16);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
