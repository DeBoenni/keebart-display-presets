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
 *
 * Motion: z advances 2 units per 100 ms frame (quantized). Hero: the
 * flying stars. Support: warp streaks, speed bars, readouts. Texture:
 * the view crosshair. Every 5000 ms there is one "wow" beat — a warp
 * pulse: 100 ms of eased anticipation (stars drift back), a 500 ms
 * ease-in-out surge forward, then a 500 ms ease-out settle. Follow-
 * through: each star drags a Bayer-dithered ghost at its position 100 ms
 * ago (left) and the warp streaks extend with a dithered tail segment
 * (right). Restraint: the speed bars encode WPM telemetry and keep exact
 * heights — no overshoot on data.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define STAR_N  60u
#define Z_MIN   120u
#define Z_RANGE 780u               /* z lives in [120, 900) */
#define FOCAL   48
#define WARP_BEAT_MS 5000u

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

/* Warp-pulse offset (in z units) for the 5000 ms beat: eased anticipation
 * drift-back, ease-in-out surge, ease-out settle, then rest. Positive
 * offset pulls the stars back (further away). */
static int warp_offset(uint32_t now) {
    uint32_t b = now % WARP_BEAT_MS;
    if (b < 100u) return 6 * kmo_ease_out(b, 100u) / 1000;                 /* 0..6 */
    if (b < 600u) return 6 - 12 * kmo_ease_in_out(b - 100u, 500u) / 1000;  /* 6..-6 */
    if (b < 1100u) return -6 + 6 * kmo_ease_out(b - 600u, 500u) / 1000;    /* -6..0 */
    return 0;
}

/* z at time now: decreases 2 units per 100 ms frame, wraps inside
 * [Z_MIN, Z_MIN+Z_RANGE), plus the eased warp-pulse offset. */
static uint32_t star_z(uint32_t z0, uint32_t now) {
    int k = (int)((now / 100u) * 2u % Z_RANGE) - warp_offset(now);
    k %= (int)Z_RANGE;
    if (k < 0) k += (int)Z_RANGE;
    return Z_MIN + (uint32_t)((int)(z0 - Z_MIN) + (int)Z_RANGE - k) % Z_RANGE;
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
        /* Follow-through: dithered ghost where the star was 100 ms ago. */
        uint32_t zp = star_z(z0, s->now_ms - 100u);
        int gx = 32 + (x * FOCAL) / (int)zp;
        int gy = 64 - (y * FOCAL) / (int)zp;
        kmo_dither_px(c, gx, gy, 5);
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
        uint32_t z3 = z2 + z2 / 6u + 8u;   /* one more tail step back */
        int px1 = 32 + (x * FOCAL) / (int)z;
        int py1 = 64 - (y * FOCAL) / (int)z;
        int px2 = 32 + (x * FOCAL) / (int)z2;
        int py2 = 64 - (y * FOCAL) / (int)z2;
        int px3 = 32 + (x * FOCAL) / (int)z3;
        int py3 = 64 - (y * FOCAL) / (int)z3;
        kso_line(c, px2, py2, px1, py1, true);
        /* Follow-through: dithered tail continuing past the streak. */
        kmo_line_d(c, px3, py3, px2, py2, 5);
    }
    /* warp speed bars driven by WPM (telemetry: exact heights, no overshoot) */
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
