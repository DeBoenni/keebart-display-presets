// Animation: always
/*
 * PoC 202 — "Waterfall" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: redraws every frame. wpm sets the flow speed of the water;
 * a recent key press drops a stone into the pool (expanding ripple).
 *
 * Left:  rock cliff edge, 8 dashed water columns plunging into a pool whose
 *        impact ripples keep expanding under the falls.
 * Right: gorge wall with moss dots and drifting mist above the pool's sine
 *        surface; the press-dropped stone leaves an expanding ripple.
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

/* Pool: sine surface line plus sparse dither fill below it. */
static void pool(kso_canvas_t *c, uint32_t now_ms, int base, int amp,
                 uint32_t xstep, uint32_t tdiv) {
    for (int x = 0; x < 64; x++) {
        int sy = base + (kso_sin32(now_ms / tdiv + (uint32_t)x * xstep) * amp) / 127;
        kso_px(c, x, sy, true);
        for (int y = sy + 1; y < 128; y++) {
            if (bayer(x, y) < 4) kso_px(c, x, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* flow speed from wpm: dash scroll period 30..90 ms */
    int w = s->wpm;
    if (w > 60) w = 60;
    uint32_t sp = 90u - (uint32_t)w;
    uint32_t off = now / sp;

    /* cliff with a jagged right edge and a top lip */
    for (int y = 6; y < 128; y++) {
        int ex = 9 + (int)(((uint32_t)y * 2246822519u >> 24) % 6u);
        kso_fill_rect(c, 0, y, ex, 1, true);
    }
    kso_hline(c, 0, 6, 20, true);

    /* 8 dashed falling water columns */
    for (int i = 0; i < 8; i++) {
        int x = 17 + i * 6;
        uint32_t ph = off + (uint32_t)i * 3u;
        for (int y = 10; y <= 101; y++) {
            if (((uint32_t)y + ph) % 8u < 4u) kso_px(c, x, y, true);
        }
    }

    pool(c, now, 103, 2, 2u, 300u);

    /* expanding impact ripples where the columns land */
    for (int k = 0; k < 3; k++) {
        int r = (int)((now / 140u + (uint32_t)k * 19u) % 40u);
        int cx = 20 + (k * 37) % 32;
        int cy = 106 + (r % 3);
        kso_px(c, cx - r, cy, true);
        kso_px(c, cx + r, cy, true);
        kso_px(c, cx - r / 2, cy + 1, true);
        kso_px(c, cx + r / 2, cy + 1, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* gorge wall on the right, jagged left edge */
    for (int y = 0; y < 128; y++) {
        int w = 9 + (int)(((uint32_t)y * 2246822519u >> 24) % 7u);
        kso_fill_rect(c, 64 - w, y, w, 1, true);
    }

    /* moss dots on the wall, a few of them blinking */
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 77u;
        int x = 64 - 2 - (int)((n >> 24) % 10u);
        int y = 6 + (int)((n >> 16) % 116u);
        if (((now / 400u + (uint32_t)i * 3u) % 5u) != 0u) kso_px(c, x, y, true);
    }

    /* drifting mist dashes crossing the gorge */
    for (int i = 0; i < 5; i++) {
        uint32_t div = 140u + (uint32_t)i * 40u;       /* >= 140, never 0 */
        int mx = 52 - (int)((now / div + (uint32_t)i * 23u) % 60u);
        int my = 16 + i * 20 + (kso_sin32(now / 500u + (uint32_t)i * 9u) * 2) / 127;
        kso_px(c, mx, my, true);
        kso_px(c, mx + 2, my, true);
        kso_px(c, mx + 4, my, true);
        kso_px(c, mx + 1, my + 1, true);
        kso_px(c, mx + 3, my + 1, true);
    }

    pool(c, now, 104, 3, 3u, 260u);

    /* recent key press = a stone dropped into the pool: expanding ripple */
    if (s->last_press_ms != 0u && now >= s->last_press_ms) {
        uint32_t p = now - s->last_press_ms;
        if (p < 1300u) {
            int sx = 16 + (int)((s->last_press_ms / 53u) % 36u);
            int r = (int)(p / 45u);
            if (r > 24) r = 24;
            int sy = 104 + (kso_sin32(now / 260u + (uint32_t)sx * 3u) * 3) / 127;
            for (int a = 0; a < 8; a++) {
                int dx = (kso_sin32((uint32_t)a * 4u + 8u) * r) / 127;
                int dy = (kso_sin32((uint32_t)a * 4u) * r) / 381;  /* 127*3: squash */
                kso_px(c, sx + dx, sy + dy, true);
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
