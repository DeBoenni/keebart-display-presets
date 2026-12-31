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
 */
#include "oled_canvas.h"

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t tick = s->now_ms / 50u;
    int speed = 1 + (int)s->wpm / 30;              /* 1..9, wpm = speed only */

    kso_draw_text_centered(c, 32, 2, "HEARTS", true);

    for (int i = 0; i < RISE_HEARTS; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 31337u;
        int sz = i % 3;
        int w = HEART_W[sz];
        int h = HEART_H[sz];
        int x0 = 2 + (int)((n >> 9) % (uint32_t)(64 - w - 4));
        int span = (int)KSO_HEIGHT + h;
        uint32_t fall = ((tick % (uint32_t)span) * (uint32_t)speed + (n & 0x3FFu)) %
                        (uint32_t)span;
        int y = (int)KSO_HEIGHT - (int)fall;       /* tip at y, rising */
        int sway = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 11u) * 3) / 127;
        kso_blit_mask(c, x0 + sway, y - h, w, h, heart_mask(sz), true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LOVE", true);

    /* big outline heart, centre of the half */
    int hx = 32 - HEART_W[2] / 2;
    int hy = 38;
    heart_outline(c, hx, hy, HEART_W[2], HEART_H[2], HEART_LARGE);

    /* beating inner pulse, phase flips every 300 ms */
    if (((s->now_ms / 300u) & 1u) == 0u) {
        kso_fill_circle(c, 32, hy + 4, 3, true);
    } else {
        kso_fill_circle(c, 32, hy + 4, 1, true);
    }

    /* total key count */
    kso_draw_text(c, 2, 92, "KEYS", true);
    draw_u32(c, 32, 92, s->left_presses + s->right_presses);

    /* scrolling EKG line along the bottom */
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
