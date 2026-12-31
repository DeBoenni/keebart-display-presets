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
 */
#include "oled_canvas.h"

/* 2-frame wing-flap period in ms from wpm (faster typing = faster flap). */
static int flap_period(int wpm) {
    int p = 900 - wpm * 6;
    if (p < 150) p = 150;
    return p;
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
    /* sun with blinking rays */
    kso_fill_circle(c, 52, 16, 5, true);
    if (((s->now_ms / 600u) & 1u) == 0u) {
        for (int a = 0; a < 8; a++) {
            int dx = (kso_sin32((uint32_t)a * 4u) * 8) / 127;
            int dy = (kso_sin32((uint32_t)a * 4u + 8u) * 8) / 127;
            kso_px(c, 52 + dx, 16 + dy, true);
        }
    }
    /* big butterfly on a 1:3 Lissajous wander */
    uint32_t t = s->now_ms / 140u;
    int bx = 32 + (kso_sin32(t) * 24) / 127;
    int by = 58 + (kso_sin32(t * 3u + 5u) * 18) / 127;
    int flap = (int)((s->now_ms / (uint32_t)flap_period(wpm)) & 1u);
    butterfly(c, bx, by, flap == 0, 1);
    /* swaying grass */
    for (int i = 0; i < 5; i++) {
        int gx = 6 + i * 13;
        for (int k = 0; k < 10; k++) {
            int sway = (kso_sin32(s->now_ms / 500u + (uint32_t)i * 7u + (uint32_t)k * 3u)
                        * (k / 3 + 1)) / 127;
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
    /* three small target flowers along the bottom */
    int fx[3] = {14, 32, 50};
    for (int i = 0; i < 3; i++) {
        kso_vline(c, fx[i], 108, 18, true);
        kso_px(c, fx[i], 103, true);
        kso_px(c, fx[i] - 2, 105, true);
        kso_px(c, fx[i] + 2, 105, true);
        kso_px(c, fx[i] - 1, 107, true);
        kso_px(c, fx[i] + 1, 107, true);
    }
    /* resting butterfly: home on the big flower; press = dart to target flower */
    uint32_t h = 5381u;
    for (int i = 0; s->last_key[i]; i++) {
        h = h * 33u + (uint32_t)(unsigned char)s->last_key[i];
    }
    int target = (int)(h % 3u);
    int bx = 32, by = 28;
    int dart = 0;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since <= 2000u) {
            int p = (int)(since > 400u ? 400u : since);   /* 0..400 */
            int tx = fx[target], ty = 98;
            bx = 32 + (tx - 32) * p / 400;
            by = 28 + (ty - 28) * p / 400;
            dart = p < 400;
        }
    }
    int per = dart ? 120 : flap_period(wpm);
    int flap = (int)((s->now_ms / (uint32_t)per) & 1u);
    butterfly(c, bx, by, flap == 0, 0);
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
