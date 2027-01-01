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
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms.
 *   HERO    — a pool swell every 6000 ms: 100 ms anticipation (the surface
 *             dips 1 px), a 500 ms ease-out swell (+3 px amplitude), a 300 ms
 *             hold, then a 400 ms ease-in-out settle. The press-dropped stone
 *             ripple is the event-driven hero on the right.
 *   SUPPORT — impact ripples and the stone ripple expand on ease-out curves
 *             (decelerating) and fade through Bayer dither; the three impact
 *             ripples are spread 600 ms apart; falling dashes dissolve into
 *             the pool through a Bayer fade.
 *   TEXTURE — pool fill keeps its Bayer dither; moss dots twinkle through
 *             Bayer density (was binary blink); mist drifts on quantized
 *             200..600 ms loops as soft dithered dashes.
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

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, bayer(x, y) < level);
}

#define WF_CYCLE 6000u

/* Pool swell envelope in px of amplitude; e = ms into the 6000 ms cycle.
 * [0,100) anticipation dip -1, [100,600) ease-out swell 0 -> +3,
 * [600,900) hold +3, [900,1300) ease-in-out settle -> 0, else rest. */
static int pool_surge(uint32_t e) {
    if (e < 100u) return -1;                       /* anticipation dip */
    if (e < 600u) {
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return (3 * t) / 256;
    }
    if (e < 900u) return 3;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 3 - (3 * t) / 256;
    }
    return 0;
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
    int surge = pool_surge(now % WF_CYCLE);

    /* flow speed from wpm: dash scroll period quantized to 100/200 ms */
    int w = s->wpm;
    if (w > 60) w = 60;
    uint32_t sp = w >= 30 ? 100u : 200u;
    uint32_t off = now / sp;

    /* cliff with a jagged right edge and a top lip */
    for (int y = 6; y < 128; y++) {
        int ex = 9 + (int)(((uint32_t)y * 2246822519u >> 24) % 6u);
        kso_fill_rect(c, 0, y, ex, 1, true);
    }
    kso_hline(c, 0, 6, 20, true);

    /* 8 dashed falling water columns; dashes dissolve into the pool through
     * a Bayer fade toward the bottom */
    for (int i = 0; i < 8; i++) {
        int x = 17 + i * 6;
        uint32_t ph = off + (uint32_t)i * 3u;
        for (int y = 10; y <= 101; y++) {
            if (((uint32_t)y + ph) % 8u < 4u) {
                int level = 16 - (y - 10) * 8 / 91;
                px_dither(c, x, y, level);
            }
        }
    }

    pool(c, now, 103, 2 + surge, 2u, 300u);

    /* impact ripples: ease-out (decelerating) expansion + Bayer fade,
     * spread 600 ms apart so they read as separate beats */
    for (int k = 0; k < 3; k++) {
        uint32_t p = (now + (uint32_t)k * 600u) % 2000u;
        int t = ease_out((int)(p * 256u / 2000u));
        int r = (24 * t) / 256;
        int level = 16 - (int)(p * 16u / 2000u);
        int cx = 20 + (k * 37) % 32;
        int cy = 106 + (r % 3);
        px_dither(c, cx - r, cy, level);
        px_dither(c, cx + r, cy, level);
        px_dither(c, cx - r / 2, cy + 1, level);
        px_dither(c, cx + r / 2, cy + 1, level);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int surge = pool_surge(now % WF_CYCLE);

    /* gorge wall on the right, jagged left edge */
    for (int y = 0; y < 128; y++) {
        int w = 9 + (int)(((uint32_t)y * 2246822519u >> 24) % 7u);
        kso_fill_rect(c, 64 - w, y, w, 1, true);
    }

    /* moss dots on the wall, twinkling through Bayer density (was binary) */
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 77u;
        int x = 64 - 2 - (int)((n >> 24) % 10u);
        int y = 6 + (int)((n >> 16) % 116u);
        uint32_t ph = (now / 400u + (uint32_t)i * 3u) % 5u;
        px_dither(c, x, y, ph == 0u ? 5 : 16);
    }

    /* drifting mist dashes crossing the gorge: quantized 200..600 ms loops,
     * drawn soft through Bayer dither */
    for (int i = 0; i < 5; i++) {
        uint32_t div = 200u + (uint32_t)i * 100u;       /* never 0 */
        int mx = 52 - (int)((now / div + (uint32_t)i * 23u) % 60u);
        int my = 16 + i * 20 + (kso_sin32(now / 500u + (uint32_t)i * 9u) * 2) / 127;
        px_dither(c, mx, my, 12);
        px_dither(c, mx + 2, my, 12);
        px_dither(c, mx + 4, my, 12);
        px_dither(c, mx + 1, my + 1, 12);
        px_dither(c, mx + 3, my + 1, 12);
    }

    pool(c, now, 104, 3 + surge, 3u, 300u);

    /* recent key press = a stone dropped into the pool: ease-out expanding
     * ripple that fades through Bayer dither (follow-through) */
    if (s->last_press_ms != 0u && now >= s->last_press_ms) {
        uint32_t p = now - s->last_press_ms;
        if (p < 1300u) {
            int sx = 16 + (int)((s->last_press_ms / 100u) % 36u);
            int t = ease_out((int)(p * 256u / 1300u));
            int r = (24 * t) / 256;
            int level = 16 - (int)(p * 16u / 1300u);
            int sy = 104 + (kso_sin32(now / 300u + (uint32_t)sx * 3u) * 3) / 127;
            for (int a = 0; a < 8; a++) {
                int dx = (kso_sin32((uint32_t)a * 4u + 8u) * r) / 127;
                int dy = (kso_sin32((uint32_t)a * 4u) * r) / 381;  /* squash */
                px_dither(c, sx + dx, sy + dy, level);
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
