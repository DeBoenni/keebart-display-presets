// Animation: always
/*
 * PoC 74 — "Flythrough" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. 3D starfield flythrough after TurtleAnimations
 * projections/perspective.py: 60 stars with hashed integer coordinates,
 * z decreasing with now_ms and wrapping, projected as x*f/z and y*f/z, with
 * near stars drawn as bigger dots. No rand() — star fields are hashes of
 * the star index, so frames are pure functions of (state, now_ms).
 *
 * Left:  the star tunnel — depth-sized dots flying past the viewer.
 * Right: the same stars drawn as radial warp streaks, over warp-speed bars
 *        driven by WPM, with the star count labelled at the top.
 */
#include "oled_canvas.h"

#define STAR_N  60u
#define Z_MIN   120u
#define Z_RANGE 780u               /* z lives in [120, 900) */
#define Z_SPEED 40u                /* one z unit per 40 ms */
#define FOCAL   48

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

/* Deterministic per-star coordinates from hashing the index. */
static void star_coords(uint32_t i, int *x, int *y, uint32_t *z0) {
    *x = (int)(hash32(i * 0x9e3779b9u + 11u) % 1280u) - 640;
    *y = (int)(hash32(i * 0x85ebca6bu + 29u) % 1280u) - 640;
    *z0 = Z_MIN + hash32(i * 0xc2b2ae35u + 47u) % Z_RANGE;
}

/* z at time now: decreases with now_ms, wraps inside [Z_MIN, Z_MIN+Z_RANGE). */
static uint32_t star_z(uint32_t z0, uint32_t now) {
    uint32_t k = (now / Z_SPEED) % Z_RANGE;
    return Z_MIN + (z0 - Z_MIN + Z_RANGE - k) % Z_RANGE;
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
    for (uint32_t i = 0; i < STAR_N; i++) {
        int x, y;
        uint32_t z0;
        star_coords(i, &x, &y, &z0);
        uint32_t z = star_z(z0, s->now_ms);
        int px = 32 + (x * FOCAL) / (int)z;
        int py = 64 - (y * FOCAL) / (int)z;
        int r = (int)(1800u / z);          /* near stars are bigger */
        if (r > 4) r = 4;
        kso_fill_circle(c, px, py, r, true);
    }
    /* view centre crosshair */
    kso_px(c, 32, 64, true);
    kso_px(c, 31, 64, true);
    kso_px(c, 33, 64, true);
    kso_px(c, 32, 63, true);
    kso_px(c, 32, 65, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    for (uint32_t i = 0; i < STAR_N; i++) {
        int x, y;
        uint32_t z0;
        star_coords(i, &x, &y, &z0);
        uint32_t z = star_z(z0, s->now_ms);
        uint32_t z2 = z + z / 6u + 8u;     /* where the star was: further out */
        int px1 = 32 + (x * FOCAL) / (int)z;
        int py1 = 64 - (y * FOCAL) / (int)z;
        int px2 = 32 + (x * FOCAL) / (int)z2;
        int py2 = 64 - (y * FOCAL) / (int)z2;
        kso_line(c, px2, py2, px1, py1, true);
    }
    /* warp speed bars driven by WPM */
    uint32_t speed = 10u + (uint32_t)s->wpm;
    if (speed > 60u) speed = 60u;
    for (int b = 0; b < 4; b++) {
        int w = (int)speed - b * 9;
        if (w < 3) w = 3;
        kso_fill_rect(c, 2, 104 + b * 6, w, 4, true);
    }
    kso_draw_text(c, 2, 1, "STARS", true);
    draw_u32(c, 38, 1, STAR_N);
    kso_draw_text(c, 2, 94, "WPM", true);
    draw_u32(c, 26, 94, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
