// Animation: balanced
/*
 * PoC 205 — "Beehive" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a skep hive with an entrance arch and 6 bees on
 * elliptical orbits around the entrance (orbit speed = wpm, 2-frame wing
 * buzz). Right: a 4x3 honeycomb whose cells fill one-by-one with total
 * presses; within 2 s after a press a bee performs a waggle dance (figure-8)
 * above the comb.
 *
 * Left:  skep (stacked coils), entrance arch, 6 orbiting bees, ground,
 *        WPM readout.
 * Right: honeycomb 4x3 filled by press count with a shimmer on filled cells,
 *        waggle-dance bee after a recent press, press + WPM readout.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the waggle dance (HERO on the right) runs a 2000ms phrase —
 *     100ms anticipation crouch, 1500ms figure-8 with ease_in_out on the
 *     loop phase, 400ms ease_out follow-through settle back to rest.
 *     Orbiting bees get a slow per-bee angular surge (2000ms sine) so the
 *     swarm never moves in lockstep.
 *   Layers: HERO = waggle dance (right) / bee swarm (left); SUPPORT = the
 *     honeycomb, whose newest cell Bayer-fades in over 200ms after the press
 *     that filled it and whose shimmer ripples 100ms-staggered per cell;
 *     TEXTURE = grass sway.
 *   Timing: wing buzz 70->100ms, shimmer 260->300ms, orbit period rounded
 *     to 100ms; every beat is a multiple of 100ms.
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

/* Orbit period in ms from wpm: faster typing, faster orbits.
 * Rounded to 100ms so the beat stays on the frame quantum. */
static int orbit_period(int wpm) {
    int p = 2200 - wpm * 14;
    if (p < 700) p = 700;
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

/* Bee: 3x2 body blob plus a 2-frame buzzing wing (100ms frame quantum). */
static void bee(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    kso_fill_rect(c, x - 1, y - 1, 3, 2, true);
    kso_px(c, x, y + 1, true);
    if (((now_ms / 100u) & 1u) == 0u) kso_px(c, x, y - 2, true);
    else kso_px(c, x + 1, y - 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "HIVE", true);
    /* skep: stacked coils */
    for (int i = 0; i < 6; i++) {
        int w = 22 + i * 7;
        int x = 32 - w / 2;
        int y = 30 + i * 6;
        kso_round_rect(c, x, y, w, 6, 3, true);
        kso_hline(c, x + 4, y + 3, w - 8, true);
    }
    /* entrance arch */
    kso_fill_round_rect(c, 27, 62, 10, 8, 4, true);
    kso_fill_round_rect(c, 29, 64, 6, 6, 3, false);
    /* ground + grass */
    kso_hline(c, 0, 72, 64, true);
    for (int i = 0; i < 5; i++) {
        int gx = 4 + i * 13 + (int)((s->now_ms / 900u + (uint32_t)i) % 3u);
        kso_vline(c, gx, 73, 3 + (i % 2) * 2, true);
    }
    /* 6 bees on elliptical orbits around the entrance (32, 64) */
    int period = orbit_period((int)s->wpm);
    uint32_t step = (uint32_t)period / 32u;
    if (step == 0u) step = 1u;
    for (int i = 0; i < 6; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 555u;
        int rx = 12 + (int)((n >> 8) % 15u);    /* 12..26 */
        int ry = 5 + (int)((n >> 16) % 6u);     /* 5..10 */
        /* organic surge: each bee's angular position breathes on its own slow
         * 2000ms sine, so the swarm surges and drifts instead of locking */
        int surge = kso_sin32(s->now_ms / 2000u + (uint32_t)i * 5u) / 16;
        uint32_t ang = (s->now_ms / step + (uint32_t)i * 11u + (uint32_t)surge) & 31u;
        int bx = 32 + (kso_sin32(ang) * rx) / 127;
        int by = 64 + (kso_sin32(ang + 8u) * ry) / 127;
        bee(c, bx, by, s->now_ms);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

/* Hex cell, pointy-top, circumradius r; filled = full of honey.
 * Filled cells are plotted pixel-by-pixel so the Bayer matrix can fade them. */
static void hex_cell(kso_canvas_t *c, int cx, int cy, int r, int filled, int level) {
    if (r < 2) return;
    int w = r * 3 / 4;
    if (w < 1) w = 1;
    if (filled) {
        for (int dy = -r; dy <= r; dy++) {
            int ay = dy < 0 ? -dy : dy;
            int hw = (ay > r / 2) ? (2 * w * (r - ay)) / r : w;
            for (int dx = -hw; dx <= hw; dx++) {
                if (bayer_on(cx + dx, cy + dy, level)) kso_px(c, cx + dx, cy + dy, true);
            }
        }
    } else {
        kso_line(c, cx, cy - r, cx + w, cy - r / 2, true);
        kso_line(c, cx + w, cy - r / 2, cx + w, cy + r / 2, true);
        kso_line(c, cx + w, cy + r / 2, cx, cy + r, true);
        kso_line(c, cx, cy + r, cx - w, cy + r / 2, true);
        kso_line(c, cx - w, cy + r / 2, cx - w, cy - r / 2, true);
        kso_line(c, cx - w, cy - r / 2, cx, cy - r, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "HONEY", true);
    uint32_t total = s->left_presses + s->right_presses;
    int n = total > 12u ? 12 : (int)total;
    uint32_t since = 0xFFFFFFFFu;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        since = s->now_ms - s->last_press_ms;
    }
    /* 4x3 honeycomb, cells fill one-by-one with total presses; the newest
     * cell Bayer-fades in over 200ms after the press that filled it */
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 4; col++) {
            int idx = row * 4 + col;
            int cx = 9 + col * 12 + ((row & 1) ? 6 : 0);
            int cy = 34 + row * 10;
            int filled = idx < n;
            int level = 16;
            if (filled && idx == n - 1 && since < 200u) {
                level = ease_out((int)(since * 256u / 200u)) * 16 / 256;
            }
            hex_cell(c, cx, cy, 7, filled, level);
            /* shimmer on filled cells, staggered per cell index so the
             * sparkle ripples across the comb (follow-through after fills) */
            if (filled && ((s->now_ms / 300u + (uint32_t)idx) % 6u) == 0u) {
                kso_px(c, cx, cy - 8, true);
            }
        }
    }
    /* HERO after a press: waggle dance, 2000ms phrase — 100ms anticipation
     * crouch, 1500ms figure-8 with ease_in_out on the loop phase, then a
     * 400ms ease_out follow-through settle from the last pose back to rest */
    if (since < 2000u) {
        int wx = 32, wy = 16;
        if (since < 100u) {
            wy = 18;                                 /* anticipation crouch */
        } else if (since < 1600u) {
            int p = (int)((since - 100u) * 256u / 1500u);
            int e = ease_in_out(p);
            uint32_t tt = (uint32_t)(e / 8);         /* eased loop phase 0..32 */
            wx = 32 + (kso_sin32(tt) * 9) / 127;
            wy = 16 + (kso_sin32(tt * 2u) * 4) / 127;
        } else {
            int p = (int)((since - 1600u) * 256u / 400u);
            int e = ease_out(p);
            wx = 31 + e / 256;                       /* settle (31,15) -> (32,16) */
            wy = 15 + e / 256;
        }
        bee(c, wx, wy, s->now_ms);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "P", true);
    draw_u32(c, 10, 120, total);
    kso_draw_text(c, 40, 120, "W", true);
    draw_u32(c, 48, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
