// Animation: balanced
/*
 * PoC 200 — "Sunrise Panorama" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. The two halves
 * are the west and east halves of one 128-px-wide sunrise vista: total key
 * presses lift the sun higher above the ridge, wpm sets the cloud speed.
 *
 * Left:  west half — ordered-dither dawn sky glowing around the sun disc,
 *        the sun half-hidden behind two far ridge layers.
 * Right: east half — the ridge layers continue, pine silhouettes stand on
 *        the near ridge, clouds drift by and a skein of birds crosses.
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

/* Static ridge line at column x (no time term: mountains do not move). */
static int ridge_y(int x, int base, int amp, uint32_t seed) {
    return base
         + (kso_sin32((uint32_t)x * 2u + seed) * amp) / 127
         + (kso_sin32((uint32_t)x * 5u + seed * 3u) * (amp / 2 + 1)) / 127;
}

/* Sun centre height: total presses lift the sun, capped — 98 (sunken into
 * the ridge) at 0 presses up to 58 (high in the sky) at 40+ presses. */
static int sun_cy_of(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    int elev = total > 40u ? 40 : (int)total;
    return 98 - elev;
}

/* Ordered-dither sky over y 0..95: vertical gradient plus a soft glow that
 * pulses gently around (glow_x, glow_y). */
static void dither_sky(kso_canvas_t *c, uint32_t now_ms, int glow_x, int glow_y) {
    for (int y = 0; y < 96; y++) {
        int level = 1 + (y * 4) / 96;                 /* 1..5 */
        for (int x = 0; x < 64; x++) {
            int dx = x - glow_x, dy = y - glow_y;
            int d2 = dx * dx + dy * dy;
            int lv = level;
            if (d2 < 900) {
                int g = 10 - d2 / 80;                  /* up to +10 at centre */
                g += (kso_sin32(now_ms / 160u + (uint32_t)(x ^ y) * 3u) * 4) / 127;
                lv += g;
            }
            if (lv > 16) lv = 16;
            if (lv > 0 && bayer(x, y) < lv) kso_px(c, x, y, true);
        }
    }
}

/* Fill from the ridge line down to the bottom: solid (dither_level 0) or
 * ordered-dithered at the given level. */
static void ridge_fill(kso_canvas_t *c, int base, int amp, uint32_t seed,
                       int dither_level) {
    for (int x = 0; x < 64; x++) {
        int ry = ridge_y(x, base, amp, seed);
        if (ry < 0) ry = 0;
        for (int y = ry; y < 128; y++) {
            if (dither_level > 0 && bayer(x, y) >= dither_level) continue;
            kso_px(c, x, y, true);
        }
    }
}

/* Drifting puffy cloud, top-left at (x, y). */
static void cloud(kso_canvas_t *c, int x, int y) {
    kso_hline(c, x, y, 11, true);
    kso_hline(c, x + 2, y - 2, 7, true);
    kso_hline(c, x + 3, y + 2, 5, true);
}

/* Bird chevron at (x, y); flap selects wing up/down. */
static void bird(kso_canvas_t *c, int x, int y, int flap) {
    kso_px(c, x, y, true);
    kso_px(c, x + 2, y, true);
    kso_px(c, x + 1, y + (flap != 0 ? 1 : -1), true);
}

/* Pine silhouette standing on the ridge at (x, base), height h. */
static void pine(kso_canvas_t *c, int x, int base, int h) {
    int hh = h > 0 ? h : 1;
    for (int t = 0; t < h; t++) {
        int hw = (t * 5) / hh;
        kso_hline(c, x - hw, base - t, 2 * hw + 1, true);
    }
    kso_vline(c, x, base, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int scx = 32;
    int scy = sun_cy_of(s);

    dither_sky(c, now, scx, scy);
    kso_draw_text_centered(c, 32, 2, "WEST", true);

    /* sun disc with slowly rotating dotted rays */
    kso_fill_circle(c, scx, scy, 9, true);
    uint32_t rot = (now / 500u) % 32u;
    for (int a = 0; a < 8; a++) {
        uint32_t ang = (uint32_t)a * 4u + rot;
        for (int t = 11; t <= 14; t += 3) {
            int dx = (kso_sin32(ang + 8u) * t) / 127;
            int dy = (kso_sin32(ang) * t) / 127;
            kso_px(c, scx + dx, scy + dy, true);
        }
    }

    /* far ridge (50% dither), then near ridge (solid): the sun slips
     * behind them when the press count is low */
    ridge_fill(c, 80, 5, 11u, 8);
    ridge_fill(c, 98, 4, 77u, 0);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* dawn glow spills in from the west edge (the sun is on the other half) */
    dither_sky(c, now, -14, 92);
    kso_draw_text_centered(c, 32, 2, "EAST", true);

    /* clouds drift across, speed set by wpm */
    int w = s->wpm;
    if (w > 130) w = 130;
    uint32_t div = 520u - (uint32_t)w * 3u;            /* >= 130 ms/px */
    for (int i = 0; i < 2; i++) {
        int cx = (int)((now / div + (uint32_t)i * 37u) % 88u) - 12;
        cloud(c, cx, 20 + i * 15);
    }

    /* a skein of birds crossing the sky */
    for (int i = 0; i < 5; i++) {
        int bx = (int)((now / 60u + (uint32_t)i * 17u) % 76u) - 6;
        int by = 30 + i * 6 + (kso_sin32(now / 300u + (uint32_t)i * 7u) * 2) / 127;
        bird(c, bx, by, (int)((now / 180u + (uint32_t)i) & 1u));
    }

    /* ridge layers continue from the west half, different seeds */
    ridge_fill(c, 76, 5, 23u, 8);
    ridge_fill(c, 96, 4, 101u, 0);

    /* pines on the near ridge */
    pine(c, 10, ridge_y(10, 96, 4, 101u) + 1, 16);
    pine(c, 34, ridge_y(34, 96, 4, 101u) + 1, 20);
    pine(c, 54, ridge_y(54, 96, 4, 101u) + 1, 14);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
