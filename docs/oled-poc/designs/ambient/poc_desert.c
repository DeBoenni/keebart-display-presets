// Animation: balanced
/*
 * PoC 201 — "Desert Night" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. A quiet desert
 * night: stars twinkle, a crescent moon hangs over the saguaros, and every
 * recent key press streaks a fresh shooting star across the milky way.
 *
 * Left:  two saguaro cacti on the sand line, crescent moon, twinkling
 *        stars, thin high cloud wisps drifting by.
 * Right: diagonal milky-way dither band with bright stars, dune contour
 *        lines, an ambient meteor now and then — plus a shooting star for
 *        each recent key press.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the shooting star (HERO on press) is a 1600ms phrase — 100ms
 *     anticipation flash at the spawn point, 900ms ease_in flight
 *     (accelerating like a real meteor), 600ms follow-through dissolve.
 *     The ambient meteor flies the same ease_in arc.
 *   Layers: HERO = the press shooting star; SUPPORT = the ambient meteor;
 *     TEXTURE = the star field (Bayer-dithered twinkle staggered 100ms per
 *     star), cloud wisps, dune contours and the milky-way dither band.
 *   Fades: meteor heads and tails fade through the existing 4x4 Bayer
 *     matrix — the tail thins with distance, the head dissolves at the end.
 *   Timing: all periods quantized to 100ms (phrase 1600ms, ambient cycle
 *     3800ms, wisp drift 200ms steps, dune sines 300/400ms).
 */
#include "oled_canvas.h"

/* 4x4 Bayer ordered-dither thresholds (0..15); const data, not writable. */
static const uint8_t BAYER[4][4] = {
    { 0, 8, 2, 10 },
    { 12, 4, 14, 6 },
    { 3, 11, 1, 9 },
    { 15, 7, 13, 5 }
};

static int bayer(int x, int y) {
    return BAYER[y & 3][x & 3];
}

/* Ordered-dither test: pixel (x,y) lights when its threshold < level (0..16). */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return bayer(x, y) < level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */
static inline int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* Twinkling star field: count pseudo-random stars in x 2..61, y 2..2+y_max.
 * TEXTURE: each star twinkles through the Bayer matrix as a density fade,
 * staggered 100ms per index; the bright phase grows a dithered plus. */
static void star_field(kso_canvas_t *c, uint32_t now_ms, int count, int y_max,
                       uint32_t seed) {
    int span = y_max > 1 ? y_max : 1;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed;
        int x = 2 + (int)((n >> 24) % 60u);
        int y = 2 + (int)((n >> 16) % (uint32_t)span);
        int level = 8 + kso_sin32((now_ms + (uint32_t)i * 100u) / 200u + (n >> 8)) * 8 / 127;
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
        if (level >= 12) {
            if (bayer_on(x - 1, y, level)) kso_px(c, x - 1, y, true);
            if (bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
            if (bayer_on(x, y - 1, level)) kso_px(c, x, y - 1, true);
            if (bayer_on(x, y + 1, level)) kso_px(c, x, y + 1, true);
        }
    }
}

/* Saguaro cactus: trunk plus two arms, base planted at (x, base). */
static void saguaro(kso_canvas_t *c, int x, int base, int h) {
    int mid = base - h / 2;                            /* arm attach height */
    kso_fill_rect(c, x - 2, base - h, 5, h, true);     /* trunk */
    kso_hline(c, x - 1, base - h - 1, 3, true);        /* crown */
    kso_fill_rect(c, x - 8, mid, 8, 4, true);          /* left arm: out */
    kso_fill_rect(c, x - 8, mid - 8, 4, 12, true);     /* left arm: up */
    kso_hline(c, x - 7, mid - 9, 2, true);
    kso_fill_rect(c, x + 1, mid - 12, 8, 4, true);     /* right arm: out */
    kso_fill_rect(c, x + 5, mid - 20, 4, 12, true);    /* right arm: up */
    kso_hline(c, x + 6, mid - 21, 2, true);
}

/* Dashed meteor: bright head at (hx, hy), tail trailing up-left. Both head
 * and tail fade through the Bayer matrix; the tail thins with distance. */
static void meteor(kso_canvas_t *c, int hx, int hy, int len, int level) {
    if (bayer_on(hx, hy, level)) kso_px(c, hx, hy, true);
    if (bayer_on(hx + 1, hy, level)) kso_px(c, hx + 1, hy, true);
    for (int k = 2; k <= len; k += 2) {
        int tl = level * (len - k) / len;
        if (bayer_on(hx - k, hy - k / 2, tl)) kso_px(c, hx - k, hy - k / 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    star_field(c, now, 16, 52, 99u);

    /* crescent moon, carved by an offset dark disc */
    kso_fill_circle(c, 47, 15, 8, true);
    kso_fill_circle(c, 51, 12, 7, false);

    /* two thin high wisps drifting across the top (linear drift is a
     * continuous loop, spec-exempt; step quantized to 200ms) */
    for (int i = 0; i < 2; i++) {
        int wx = (int)((now / 200u + (uint32_t)i * 40u) % 84u) - 10;
        int wy = 6 + i * 8;
        kso_hline(c, wx, wy, 8, true);
        kso_hline(c, wx + 2, wy + 1, 4, true);
    }

    /* sand line with light dither below, then the cacti */
    kso_hline(c, 0, 122, 64, true);
    for (int y = 123; y < 128; y++) {
        for (int x = 0; x < 64; x++) {
            if (bayer(x, y) < 3) kso_px(c, x, y, true);
        }
    }
    saguaro(c, 14, 122, 46);
    saguaro(c, 46, 122, 34);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* milky way: diagonal ordered-dither band, solid on its spine */
    for (int y = 0; y < 112; y++) {
        for (int x = 0; x < 64; x++) {
            int d = x + y - 64;
            if (d < 0) d = -d;
            if (d < 18 && bayer(x, y) < 18 - d) kso_px(c, x, y, true);
        }
    }
    /* bright stars scattered inside the band */
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 748796421u + 31u;
        int x = 2 + (int)((n >> 24) % 60u);
        int y = 4 + (int)((n >> 16) % 100u);
        int d = x + y - 64;
        if (d < 0) d = -d;
        if (d < 12) kso_fill_rect(c, x, y, 2, 2, true);
    }

    /* dune contours: two drifting sine lines + light sand fill below */
    for (int x = 0; x < 64; x++) {
        int y1 = 106 + (kso_sin32(now / 300u + (uint32_t)x * 3u) * 4) / 127;
        int y2 = 114 + (kso_sin32(now / 400u + (uint32_t)x * 5u + 11u) * 5) / 127;
        kso_px(c, x, y1, true);
        kso_px(c, x, y2, true);
    }
    for (int y = 118; y < 128; y++) {
        for (int x = 0; x < 64; x++) {
            if (bayer(x, y) < 4) kso_px(c, x, y, true);
        }
    }

    /* SUPPORT: ambient meteor every 3800ms, 900ms ease_in flight */
    uint32_t m = now % 3800u;
    if (m >= 1500u && m < 2400u) {
        int q = (int)((m - 1500u) * 256u / 900u);
        int e = ease_in(q);
        meteor(c, 6 + 40 * e / 256, 10 + 24 * e / 256, 14, 16);
    }

    /* HERO: recent key press = a fresh shooting star, 1600ms phrase —
     * 100ms anticipation flash at the spawn point, 900ms ease_in flight
     * (accelerating like a real meteor), 600ms follow-through dissolve. */
    if (s->last_press_ms != 0u && now >= s->last_press_ms) {
        uint32_t p = now - s->last_press_ms;
        if (p < 1600u) {
            if (p < 100u) {
                meteor(c, 6, 8, 4, 16);                    /* anticipation */
            } else if (p < 1000u) {
                int q = (int)((p - 100u) * 256u / 900u);
                int e = ease_in(q);
                meteor(c, 6 + 50 * e / 256, 8 + 30 * e / 256, 16, 16);
            } else {
                int lvl = 16 - (int)((p - 1000u) * 16u / 600u);
                meteor(c, 56, 38, 16, lvl);                /* dissolve */
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
