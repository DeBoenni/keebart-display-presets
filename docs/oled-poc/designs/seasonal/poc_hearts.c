// Animation: always
/*
 * PoC 37 — "Floating Hearts" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. Every heart is a pure function of now_ms and wpm
 * (rise speed only), so frames are deterministic and typing just speeds the
 * column up. Three sprite sizes cycle down the left half; the right half
 * pulses one big outline heart and counts the keys.
 *
 * Left:  twelve hearts of three sizes (5x4, 9x7, 13x10 sprites) rising and
 *        wrapping on hashed phases, swaying sideways on a sine.
 * Right: a large heart outline with a beating inner pulse, the total key
 *        count, and a scrolling heartbeat (EKG) line along the bottom.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the inner pulse — eased beat (period quantized to 100 ms from
 *            BPM = 45 + wpm): anticipation dip to r=1, ease_out expansion
 *            to r=3, ease_in_out settle to r=2, hold; replaces the old
 *            binary 300 ms flip.
 *   SUPPORT: rising hearts — per-heart durations of 4000..7000 ms (wpm
 *            shortens them in 100 ms steps), sine sway arcs with 100 ms
 *            phase stagger (cap 400 ms), and a Bayer-dithered ease_in fade
 *            at the top edge so hearts dissolve instead of popping.
 *   TEXTURE: the scrolling EKG trace — a continuous loop, the one place
 *            linear motion is allowed.
 *   Anchor:  HEARTS/LOVE titles and the KEYS count hold still (restraint).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Dithered sprite blit: mask pixels lit via the Bayer level (0..16). */
static void blit_dither(kso_canvas_t *c, int x, int y, int w, int h,
                        const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7)))
                dpx(c, x + i, y + j, level);
        }
    }
}

#define RISE_HEARTS 12

/* Heart sprites, row-major MSB-first. */
static const uint8_t HEART_SMALL[4] = {0xD8, 0xF8, 0x70, 0x20};                 /* 5x4 */
static const uint8_t HEART_MED[14] = {                                          /* 9x7 */
    0x63, 0x00, 0xF7, 0x80, 0xFF, 0x80, 0x7F, 0x00,
    0x3E, 0x00, 0x1C, 0x00, 0x08, 0x00
};
static const uint8_t HEART_LARGE[20] = {                                        /* 13x10 */
    0x20, 0x60, 0x78, 0xF0, 0xFF, 0xF8, 0xFF, 0xF8, 0x7F, 0xF0,
    0x3E, 0xE0, 0x1E, 0x80, 0x0F, 0x80, 0x07, 0x00, 0x02, 0x00
};
static const int HEART_W[3] = {5, 9, 13};
static const int HEART_H[3] = {4, 7, 10};

static const uint8_t *heart_mask(int sz) {
    if (sz == 0) return HEART_SMALL;
    if (sz == 1) return HEART_MED;
    return HEART_LARGE;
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

/* Paint only the mask pixels that touch an unset/outside neighbour. */
static void heart_outline(kso_canvas_t *c, int x, int y,
                          int w, int h, const uint8_t *m) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if ((m[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) == 0u) continue;
            bool edge = false;
            if (i == 0 || j == 0 || i == w - 1 || j == h - 1) {
                edge = true;
            } else {
                if ((m[j * stride + ((i - 1) >> 3)] & (uint8_t)(0x80u >> ((i - 1) & 7))) == 0u) edge = true;
                if ((m[j * stride + ((i + 1) >> 3)] & (uint8_t)(0x80u >> ((i + 1) & 7))) == 0u) edge = true;
                if ((m[(j - 1) * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) == 0u) edge = true;
                if ((m[(j + 1) * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) == 0u) edge = true;
            }
            if (edge) kso_px(c, x + i, y + j, true);
        }
    }
}

/* Beat period in ms, quantized to 100 ms: BPM = 45 + wpm. */
static uint32_t beat_period(const kso_state_t *s) {
    uint32_t bpm = 45u + (uint32_t)s->wpm;
    uint32_t period = (60000u / bpm + 50u) / 100u * 100u;
    if (period < 300u) period = 300u;
    return period;
}

/* Eased pulse radius 1..3 over one period: anticipation dip to 1,
 * ease_out expansion to 3, ease_in_out settle to 2, hold at 2. */
static int pulse_r(uint32_t now, uint32_t period) {
    uint32_t ph = now % period;
    uint32_t p1 = period / 4u;
    uint32_t p2 = period / 2u;
    uint32_t p3 = (period * 3u) / 4u;
    if (ph < p1)
        return 2 - (ease_in_out((int)(ph * 256u / p1)) * 1) / 256;
    if (ph < p2)
        return 1 + (ease_out((int)((ph - p1) * 256u / (p2 - p1))) * 2) / 256;
    if (ph < p3)
        return 3 - (ease_in_out((int)((ph - p2) * 256u / (p3 - p2))) * 1) / 256;
    return 2;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "HEARTS", true);

    for (int i = 0; i < RISE_HEARTS; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 31337u;
        int sz = i % 3;
        int w = HEART_W[sz];
        int h = HEART_H[sz];
        int x0 = 2 + (int)((n >> 9) % (uint32_t)(64 - w - 4));
        /* per-heart duration 4000..7000 ms; typing shortens it in 100 ms
         * steps (wpm/10 * 100 ms), floored at 2000 ms */
        uint32_t dur = 4000u + (uint32_t)(i % 4) * 1000u -
                       (uint32_t)(s->wpm / 10u) * 100u;
        if (dur < 2000u) dur = 2000u;
        uint32_t ph = (s->now_ms + (n & 0x3FFu) * 4u) % dur;
        int span = (int)KSO_HEIGHT + h;
        int fall = (int)(ph * 256u / dur) * span / 256;
        int y = (int)KSO_HEIGHT - fall;       /* tip at y, rising */
        int sway = (kso_sin32((s->now_ms + (uint32_t)(i % 5) * 100u) / 300u +
                              (uint32_t)i * 11u) * 3) / 127;
        /* Bayer-dithered ease_in fade over the top 24 rows */
        int top = y - h;
        int level = 16;
        if (top < 24)
            level = 16 - (ease_in((24 - top) * 256 / 24) * 16) / 256;
        blit_dither(c, x0 + sway, top, w, h, heart_mask(sz), level);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LOVE", true);

    /* big outline heart, centre of the half (static anchor) */
    int hx = 32 - HEART_W[2] / 2;
    int hy = 38;
    heart_outline(c, hx, hy, HEART_W[2], HEART_H[2], HEART_LARGE);

    /* beating inner pulse on the eased beat curve (hero) */
    kso_fill_circle(c, 32, hy + 4, pulse_r(s->now_ms, beat_period(s)), true);

    /* total key count */
    kso_draw_text(c, 2, 92, "KEYS", true);
    draw_u32(c, 32, 92, s->left_presses + s->right_presses);

    /* scrolling EKG line along the bottom (continuous loop) */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int d = x - (int)((s->now_ms / 6u) % 64u);
        if (d < 0) d = -d;
        int hgt = d < 3 ? 6 - d * 2 : (d < 5 ? 1 : 0);
        kso_px(c, x, 112 - hgt, true);
        if (d < 5) kso_px(c, x, 112, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
