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

/* Twinkling star field: count pseudo-random stars in x 2..61, y 2..2+y_max.
 * Most of the time a single pixel; every 4th tick a bright plus. */
static void star_field(kso_canvas_t *c, uint32_t now_ms, int count, int y_max,
                       uint32_t seed) {
    int span = y_max > 1 ? y_max : 1;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed;
        int x = 2 + (int)((n >> 24) % 60u);
        int y = 2 + (int)((n >> 16) % (uint32_t)span);
        if (((now_ms / 200u + (uint32_t)i * 7u) % 4u) != 0u) {
            kso_px(c, x, y, true);
        } else {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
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

/* Dashed meteor: bright head at (hx, hy), tail trailing up-left. */
static void meteor(kso_canvas_t *c, int hx, int hy, int len) {
    kso_px(c, hx, hy, true);
    kso_px(c, hx + 1, hy, true);
    for (int k = 2; k <= len; k += 2) {
        kso_px(c, hx - k, hy - k / 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    star_field(c, now, 16, 52, 99u);

    /* crescent moon, carved by an offset dark disc */
    kso_fill_circle(c, 47, 15, 8, true);
    kso_fill_circle(c, 51, 12, 7, false);

    /* two thin high wisps drifting across the top */
    for (int i = 0; i < 2; i++) {
        int wx = (int)((now / 230u + (uint32_t)i * 40u) % 84u) - 10;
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
        int y2 = 114 + (kso_sin32(now / 430u + (uint32_t)x * 5u + 11u) * 5) / 127;
        kso_px(c, x, y1, true);
        kso_px(c, x, y2, true);
    }
    for (int y = 118; y < 128; y++) {
        for (int x = 0; x < 64; x++) {
            if (bayer(x, y) < 4) kso_px(c, x, y, true);
        }
    }

    /* ambient meteor every 3.8 s, visible for 0.9 s */
    uint32_t m = now % 3800u;
    if (m >= 1500u && m < 2400u) {
        uint32_t p = m - 1500u;
        meteor(c, 6 + (int)(p / 5u), 10 + (int)(p / 9u), 14);
    }

    /* recent key press = a fresh shooting star */
    if (s->last_press_ms != 0u && now >= s->last_press_ms) {
        uint32_t p = now - s->last_press_ms;
        if (p < 1500u) meteor(c, 6 + (int)(p / 12u), 8 + (int)(p / 20u), 16);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
