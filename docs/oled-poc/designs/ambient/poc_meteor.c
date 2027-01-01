// Animation: always
/*
 * PoC 89 — "Meteor Shower" (OLED 64x128, Sofle Choc Pro).
 *
 * Night sky: hashed twinkling stars plus meteors that spawn in 800 ms
 * hash-of-time buckets and streak diagonally; meteor speed scales with WPM.
 * Always mode. Inspired by TurtleAnimations interactive/keyboard_fireworks.py
 * (burst streaks spawned per event bucket) and physics/galaxy.py
 * (hashed starfield).
 *
 * Left:  starfield + meteor streaks over a hill horizon.
 * Right: active meteor count, speed in px/s, next-bucket countdown, and a
 *        twinkling mini star box.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: each meteor (HERO) flies a 1400ms phrase inside its bucket —
 *     100ms anticipation flash at the spawn point, 700ms ease_in flight
 *     (accelerating like a real meteor), then a 600ms follow-through where
 *     the tail lingers at the end point and Bayer-fades out after the head
 *     is gone. Straight streaks are kept on purpose (restraint: a curving
 *     meteor reads wrong); the easing supplies the organic feel.
 *   SUPPORT — the tail: plotted pixel-by-pixel through the Bayer matrix,
 *     dimming with distance behind the head.
 *   TEXTURE — the starfield and mini star box twinkle as Bayer density
 *     fades on quantized 300ms steps instead of binary hash drops.
 *   Timing: bucket 800ms, phrase 1400ms, twinkle 300ms — all multiples of
 *     100ms. Telemetry (count / speed / countdown) stays linear.
 */
#include "oled_canvas.h"

#define MET_BUCKET_MS 800u
#define MET_WINDOW 3u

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
static inline int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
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

/* 5x7 font scaled 2x, centred on cx. */
static void draw_big2(kso_canvas_t *c, int cx, int y, const char *txt) {
    int n = 0;
    while (txt[n]) n++;
    int total = n * 12 - 2;
    int x0 = cx - total / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)txt[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 12 + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

/* TEXTURE: hashed starfield with a Bayer-dithered twinkle (brightness is a
 * density fade) on a quantized 300ms step. */
static void starfield(kso_canvas_t *c, uint32_t now, int count, int ymax) {
    uint32_t tw = now / 300u;
    if (ymax < 1) ymax = 1;
    for (int i = 0; i < count; i++) {
        int x = (int)(hash32((uint32_t)i * 3u + 11u) & 63u);
        int y = (int)(hash32((uint32_t)i * 5u + 7u) % (uint32_t)ymax);
        int level = 6 + (int)(hash32((uint32_t)i * 17u + tw) & 7u) * 2;  /* 6..20 */
        if (level > 16) level = 16;
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
        if (level >= 14 && (hash32((uint32_t)i + 99u) & 7u) == 0u) {
            if (bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
            if (bayer_on(x, y + 1, level)) kso_px(c, x, y + 1, true);
        }
    }
}

/* One meteor per spawned 800 ms bucket; returns active count, max speed.
 * Each meteor flies a 1400ms phrase: 100ms anticipation flash, 700ms
 * ease_in flight, 600ms follow-through tail fade (Bayer dither). */
static int meteors(kso_canvas_t *c, uint32_t now, uint32_t wpm, bool draw, int *maxv) {
    uint32_t cur = now / MET_BUCKET_MS;
    int count = 0;
    *maxv = 0;
    for (uint32_t k = 0; k < MET_WINDOW; k++) {
        if (k > cur) break;
        uint32_t b = cur - k;
        uint32_t h = hash32(b ^ 0x1be7u);
        if ((h & 3u) == 3u) continue;             /* 75% of buckets spawn one */
        count++;
        int dir = (h & 8u) ? 1 : -1;             /* down-right / down-left */
        int sx = 6 + (int)((h >> 4) & 47u);
        int sy = 2 + (int)((h >> 9) & 23u);
        int v = 40 + (int)wpm * 2 + (int)((h >> 14) & 31u);
        if (v > 220) v = 220;
        if (v > *maxv) *maxv = v;
        if (draw) {
            int len = 5 + (int)((h >> 20) & 7u);
            uint32_t t = now - b * MET_BUCKET_MS;
            int travel = v * 700 / 1000;         /* px covered in the flight */
            if (t < 100u) {
                /* anticipation: 1-frame flash at the spawn point */
                kso_fill_circle(c, sx, sy, 1, true);
                kso_line(c, sx - dir * 3, sy - 2, sx, sy, true);
            } else if (t < 800u) {
                /* eased flight: ease_in — slow release, accelerating streak */
                int p = (int)((t - 100u) * 256u / 700u);
                int e = ease_in(p);
                int hx = sx + dir * travel * e / 256;
                int hy = sy + (travel * 2 / 3) * e / 256;
                /* SUPPORT: tail dimming with distance through Bayer dither */
                for (int k2 = 0; k2 <= len; k2++) {
                    int lvl = 16 - k2 * 12 / len;
                    if (bayer_on(hx - dir * k2, hy - (k2 * 2) / 3, lvl))
                        kso_px(c, hx - dir * k2, hy - (k2 * 2) / 3, true);
                }
                kso_fill_circle(c, hx, hy, 1, true);  /* bright head */
            } else if (t < 1400u) {
                /* follow-through: head gone, tail lingers at the end point
                 * and Bayer-fades out over 600ms */
                int fx = sx + dir * travel;
                int fy = sy + travel * 2 / 3;
                int lvl = 16 - (int)((t - 800u) * 16u / 600u);
                for (int k2 = 0; k2 <= len; k2++) {
                    int tl = lvl * (len - k2) / len;
                    if (bayer_on(fx - dir * k2, fy - (k2 * 2) / 3, tl))
                        kso_px(c, fx - dir * k2, fy - (k2 * 2) / 3, true);
                }
            }
        }
    }
    return count;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    starfield(c, now, 30, 116);
    int maxv;
    meteors(c, now, s->wpm, true, &maxv);
    kso_hline(c, 0, 122, 64, true);
    kso_line(c, 4, 122, 20, 112, true);
    kso_line(c, 20, 112, 36, 122, true);
    kso_line(c, 44, 122, 56, 114, true);
    kso_line(c, 56, 114, 63, 122, true);
    kso_draw_text(c, 2, 2, "NIGHT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int maxv;
    int count = meteors(c, now, s->wpm, false, &maxv);

    kso_draw_text_centered(c, 32, 4, "METEORS", true);
    char n[4];
    if (count < 10) {
        n[0] = (char)('0' + count);
        n[1] = '\0';
    } else {
        n[0] = (char)('0' + count / 10);
        n[1] = (char)('0' + count % 10);
        n[2] = '\0';
    }
    draw_big2(c, 32, 18, n);

    kso_draw_text(c, 2, 40, "SPEED", true);
    draw_u32(c, 44, 40, (uint32_t)maxv);
    kso_draw_text(c, 2, 50, "PX/S", true);

    uint32_t next = MET_BUCKET_MS - (now % MET_BUCKET_MS);
    kso_draw_text(c, 2, 62, "NEXT", true);
    draw_u32(c, 32, 62, next);
    kso_draw_text(c, 52, 62, "MS", true);

    /* twinkling mini star box (Bayer density fade, 300ms quantized) */
    kso_rect(c, 2, 76, 60, 34, true);
    uint32_t tw = now / 300u;
    for (int i = 0; i < 14; i++) {
        int x = 4 + (int)(hash32((uint32_t)i * 13u + tw * 31u) % 56u);
        int y = 78 + (int)(hash32((uint32_t)i * 29u + tw * 17u) % 30u);
        int level = 6 + (int)(hash32((uint32_t)i * 7u + tw) & 7u) * 2;
        if (level > 16) level = 16;
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
    }
    kso_draw_text_centered(c, 32, 116, "SHOWER", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
