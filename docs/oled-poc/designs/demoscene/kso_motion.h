#pragma once
/*
 * kso_motion.h — Integer easing + dither helpers for 64x128 1-bit OLED animations.
 *
 * Motion principles adapted from motion-skills (animation-principles +
 * motion-art-direction) and docs/oled-poc/MOTION_SPEC.md for the hardware
 * constraints: 10 fps (100 ms frame quantization), integer-only math,
 * stateless rendering.
 *
 * Easing functions return per-mille progress (0..1000). t = elapsed ms since
 * the move started, dur = total duration ms. All clamp t to [0, dur].
 * Pick durations as multiples of 100 ms so each frame lands on a distinct
 * easing step. Quadratic curves keep the math cheap (one multiply per call).
 *
 * Usage:
 *   int progress = kmo_ease_out(elapsed_ms, 400);  // 0..1000
 *   int x = start_x + (target_x - start_x) * progress / 1000;
 *
 * Overflow note: t*t*1000 overflows uint32 for dur > ~2000 ms. For longer
 * moves, normalize time first: kmo_ease_out(t * 1000 / dur, 1000) or use
 * the _long variants below.
 */
#include <stdint.h>
#include "oled_canvas.h"

/* Ease-out (decelerate into rest): fast start, gentle settle.
 * Use for entrances, landings, and anything that should feel like it
 * "arrives". cubic-bezier(0.16, 1, 0.3, 1) equivalent. */
static inline int kmo_ease_out(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    uint32_t r = dur - t;
    return 1000 - (int)(r * r * 1000u / (dur * dur));
}

/* Ease-in (accelerate away): gentle start, fast exit.
 * Use for exits and anything that should feel like it "launches".
 * cubic-bezier(0.7, 0, 0.84, 0) equivalent. */
static inline int kmo_ease_in(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    return (int)(t * t * 1000u / (dur * dur));
}

/* Ease-in-out (symmetric): slow start, fast middle, slow end.
 * Use for repositioning moves that stay on screen.
 * cubic-bezier(0.65, 0, 0.35, 1) equivalent. */
static inline int kmo_ease_in_out(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    uint32_t half = dur / 2u;
    if (t < half) {
        return (int)(2u * t * t * 1000u / (dur * dur));
    }
    uint32_t r = dur - t;
    return 1000 - (int)(2u * r * r * 1000u / (dur * dur));
}

/* Ease-out with ~10% overshoot then settle: playful pops, impacts, and
 * branded moments. Peak overshoot around 60-70% through the duration.
 * cubic-bezier(0.34, 1.56, 0.64, 1) equivalent. */
static inline int kmo_ease_out_back(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    int p = (int)(t * 1000u / dur); /* 0..1000 */
    int q = p - 1000;               /* -1000..0 = (t-1) in per-mille */
    int q2 = q * q / 1000;          /* (t-1)^2 per-mille */
    int q3 = q2 * q / 1000;         /* (t-1)^3 per-mille */
    return 1000 + (2702 * q3 + 1702 * q2) / 1000;
}

/* Overflow-safe ease-out for long durations (>2s).
 * Normalizes t to per-mille first, then eases with dur=1000. */
static inline int kmo_ease_out_long(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    return kmo_ease_out(t * 1000u / dur, 1000u);
}

/* Overflow-safe ease-in for long durations (>2s). */
static inline int kmo_ease_in_long(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    return kmo_ease_in(t * 1000u / dur, 1000u);
}

/* Overflow-safe ease-in-out for long durations (>2s). */
static inline int kmo_ease_in_out_long(uint32_t t, uint32_t dur) {
    if (t >= dur) return 1000;
    return kmo_ease_in_out(t * 1000u / dur, 1000u);
}

/* 4x4 Bayer ordered-dither matrix (from MOTION_SPEC.md). On a 1-bit display
 * "opacity" is simulated with dither density: a pixel lights up when
 * BAYER4[(y&3)*4+(x&3)] < level. level 0 = fully off, 16 = fully on. */
static const uint8_t KMO_BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: on when the Bayer threshold at (x,y) is below level (0..16).
 * Use for fade-in transitions, ghost trails, ambient texture density.
 * Add-only: an already-lit pixel is never cleared, so dithered fades and
 * ghost trails can overlay existing art without punching holes in it. */
static inline bool kmo_dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return false;
    if (kso_get_px(c, x, y)) return true;
    if (level >= 16) {
        kso_px(c, x, y, true);
        return true;
    }
    bool on = KMO_BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level;
    if (on) kso_px(c, x, y, true);
    return on;
}

/* Dithered horizontal line at opacity level (0..16). */
static inline void kmo_dither_hline(kso_canvas_t *c, int x, int y, int w, int level) {
    for (int i = 0; i < w; i++) kmo_dither_px(c, x + i, y, level);
}

/* Plot helper: level 16 = solid, lower = 4x4 Bayer-dithered density. */
static inline void kmo_plot(kso_canvas_t *c, int x, int y, int level) {
    if (level >= 16) kso_px(c, x, y, true);
    else kmo_dither_px(c, x, y, level);
}

/* Dithered line: Bresenham plotting through the 4x4 Bayer matrix.
 * level 16 = solid; lower = dithered (fade-in / ghost trail). */
static inline void kmo_line_d(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        kmo_plot(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Fade level (0..16) for a transition of duration dur ms, `dur` ms after
 * start: ease-out from 0 to 16 (appearing) or 16 to 0 (disappearing). */
static inline int kmo_fade_in_level(uint32_t t, uint32_t dur) {
    return kmo_ease_out(t, dur) * 16 / 1000;
}

static inline int kmo_fade_out_level(uint32_t t, uint32_t dur) {
    return 16 - kmo_ease_in(t, dur) * 16 / 1000;
}
