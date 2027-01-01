// Animation: balanced
/*
 * PoC 207 — "Meadow Butterflies" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a big butterfly wandering a Lissajous path with a
 * 2-frame wing flap (flap rate = wpm) over swaying grass and a blinking
 * sun. Right: a flower close-up with a smaller butterfly resting on it; a
 * press makes it dart to a new target flower (hash of last_key) among the
 * three small flowers along the bottom, then return after 2 s.
 *
 * Left:  Lissajous butterfly with 2-frame wings, swaying grass, sun,
 *        WPM readout.
 * Right: big flower close-up + resting butterfly; press = dart to one of
 *        three flowers (hash of last_key); wpm = flap rate.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the dart (HERO on the right) is a 2100ms phrase — 100ms
 *     anticipation crouch (2px dip, wings folded), 400ms ease_in_out dart
 *     along a bowed arc, 1100ms nectar-bob rest, 300ms ease_in_out return
 *     along the opposite arc ending 2px high, 200ms ease_out follow-through
 *     settle. Flap period is rounded to 100ms.
 *   Layers: HERO = the dart flight (right) / Lissajous wanderer (left);
 *     SUPPORT = wing flap and the sun, whose rays now pulse through the
 *     Bayer matrix instead of binary blinking; TEXTURE = grass and the
 *     three target flowers, swaying on 100ms-staggered sines.
 *   Timing: every beat is a multiple of 100ms.
 */
#include "oled_canvas.h"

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

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256 + 8u)) * 128) / 127;
}

/* 2-frame wing-flap period in ms from wpm (faster typing = faster flap).
 * Rounded to 100ms so the flap stays on the frame quantum. */
static int flap_period(int wpm) {
    int p = 900 - wpm * 6;
    if (p < 200) p = 200;
    return (p / 100) * 100;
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

/* Butterfly centered at (cx, cy); open=1 wings spread, 0 folded; big=1 large. */
static void butterfly(kso_canvas_t *c, int cx, int cy, int open, int big) {
    int bh = big ? 8 : 5;
    kso_vline(c, cx, cy - bh / 2, bh + 1, true);
    kso_px(c, cx - 1, cy - bh / 2 - 1, true);   /* antennae */
    kso_px(c, cx + 1, cy - bh / 2 - 1, true);
    int w = open ? (big ? 7 : 5) : 2;
    int h = open ? (big ? 5 : 4) : (big ? 3 : 2);
    for (int dx = 1; dx <= w; dx++) {
        for (int dy = -h; dy <= h; dy++) {
            if (dx * dx * h * h + dy * dy * w * w <= w * w * h * h) {
                kso_px(c, cx - dx, cy - 1 + dy, true);
                kso_px(c, cx + dx, cy - 1 + dy, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int wpm = (int)s->wpm;
    kso_draw_text_centered(c, 32, 2, "MEADOW", true);
    /* sun with rays that pulse through the Bayer matrix (density fade
     * instead of a binary blink) */
    kso_fill_circle(c, 52, 16, 5, true);
    int ray_level = 8 + kso_sin32(s->now_ms / 600u) * 8 / 127;   /* 0..16 */
    for (int a = 0; a < 8; a++) {
        int dx = (kso_sin32((uint32_t)a * 4u) * 8) / 127;
        int dy = (kso_sin32((uint32_t)a * 4u + 8u) * 8) / 127;
        if (bayer_on(52 + dx, 16 + dy, ray_level)) kso_px(c, 52 + dx, 16 + dy, true);
    }
    /* big butterfly on a 1:3 Lissajous wander (sinusoidal = naturally eased) */
    uint32_t t = s->now_ms / 200u;
    int bx = 32 + (kso_sin32(t) * 24) / 127;
    int by = 58 + (kso_sin32(t * 3u + 5u) * 18) / 127;
    int flap = (int)((s->now_ms / (uint32_t)flap_period(wpm)) & 1u);
    butterfly(c, bx, by, flap == 0, 1);
    /* swaying grass, each blade staggered 100ms after the previous */
    for (int i = 0; i < 5; i++) {
        int gx = 6 + i * 13;
        for (int k = 0; k < 10; k++) {
            int sway = (kso_sin32((s->now_ms + (uint32_t)i * 100u) / 500u
                        + (uint32_t)k * 3u) * (k / 3 + 1)) / 127;
            kso_px(c, gx + sway, 127 - k, true);
        }
    }
    /* a couple of ground flowers */
    for (int i = 0; i < 3; i++) {
        int fx = 20 + i * 12;
        kso_px(c, fx, 112, true);
        kso_px(c, fx - 1, 111, true);
        kso_px(c, fx + 1, 111, true);
        kso_px(c, fx, 110, true);
    }
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 122, "W", true);
    draw_u32(c, 10, 122, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int wpm = (int)s->wpm;
    kso_draw_text_centered(c, 32, 2, "POLLEN", true);
    /* big flower close-up: stem + leaves, 6 petals, centre */
    kso_vline(c, 32, 43, 58, true);
    kso_line(c, 32, 58, 24, 62, true);
    kso_line(c, 24, 62, 28, 66, true);
    kso_line(c, 32, 66, 40, 70, true);
    kso_line(c, 40, 70, 36, 74, true);
    const int pet[6][2] = {{11, 0}, {5, 9}, {-5, 9}, {-11, 0}, {-5, -9}, {5, -9}};
    for (int a = 0; a < 6; a++) {
        kso_fill_circle(c, 32 + pet[a][0], 36 + pet[a][1], 6, true);
    }
    kso_fill_circle(c, 32, 36, 7, false);
    kso_fill_circle(c, 32, 36, 4, true);
    kso_px(c, 30, 34, false);                 /* seed holes */
    kso_px(c, 34, 38, false);
    /* three small target flowers along the bottom, swaying on 100ms-
     * staggered sines (TEXTURE layer) */
    int fx[3] = {14, 32, 50};
    for (int i = 0; i < 3; i++) {
        int sway = kso_sin32((s->now_ms + (uint32_t)i * 100u) / 600u) / 127;
        int fxi = fx[i] + sway;
        kso_vline(c, fxi, 108, 18, true);
        kso_px(c, fxi, 103, true);
        kso_px(c, fxi - 2, 105, true);
        kso_px(c, fxi + 2, 105, true);
        kso_px(c, fxi - 1, 107, true);
        kso_px(c, fxi + 1, 107, true);
    }
    /* resting butterfly: home on the big flower; press = dart to target
     * flower. HERO phrase (2100ms): 100ms anticipation crouch, 400ms eased
     * arc out, 1100ms nectar-bob rest, 300ms eased arc home ending 2px high,
     * 200ms ease_out follow-through settle. */
    uint32_t h = 5381u;
    for (int i = 0; s->last_key[i]; i++) {
        h = h * 33u + (uint32_t)(unsigned char)s->last_key[i];
    }
    int target = (int)(h % 3u);
    int bx = 32, by = 28;
    bool crouch = false;
    bool flying = false;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2100u) {
            int tx = fx[target], ty = 98;
            if (since < 100u) {
                by = 30;                        /* anticipation: 2px crouch */
                crouch = true;
            } else if (since < 500u) {
                int p = (int)((since - 100u) * 256u / 400u);
                int e = ease_in_out(p);
                int arc = kso_sin32((uint32_t)(p * 16 / 256)) * 6 / 127;
                bx = 32 + (tx - 32) * e / 256 + arc;   /* bowed arc out */
                by = 30 + (ty - 30) * e / 256;
                flying = true;
            } else if (since < 1600u) {
                bx = tx;
                by = ty + kso_sin32((since - 500u) / 300u) / 127;  /* nectar bob */
            } else if (since < 1900u) {
                int p = (int)((since - 1600u) * 256u / 300u);
                int e = ease_in_out(p);
                int arc = kso_sin32((uint32_t)(p * 16 / 256)) * 6 / 127;
                bx = tx + (32 - tx) * e / 256 - arc;   /* opposite arc home */
                by = ty + (26 - ty) * e / 256;         /* ends 2px high */
                flying = true;
            } else {
                int p = (int)((since - 1900u) * 256u / 200u);
                int e = ease_out(p);
                by = 26 + 2 * e / 256;          /* follow-through: settle 26->28 */
            }
        }
    }
    int per = (crouch || flying) ? 100 : flap_period(wpm);
    int flap = (int)((s->now_ms / (uint32_t)per) & 1u);
    butterfly(c, bx, by, !crouch && flap == 0, 0);
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
