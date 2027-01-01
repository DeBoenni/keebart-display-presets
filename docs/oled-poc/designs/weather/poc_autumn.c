// Animation: balanced
/*
 * PoC 21 — "Autumn" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. Leaf fall speed
 * and gust strength scale with wpm; the leaf pile on the right grows with
 * total keypresses.
 *
 * Left:  tumbling leaf glyphs spiral down from a branch at the top, swaying
 *        sideways on a slow sine, plus one hero leaf that detaches from the
 *        branch on a 3000 ms cycle.
 * Right: horizontal gust lines ripple across the upper half above a leaf
 *        pile that grows with total keypresses, with a press counter.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_in for the hero leaf's gravity fall, ease_out for the
 *   press-reactive pop of the newest pile leaf, ease_in_out for the gust
 *   swell envelope. Ambient drift stays linear per spec; every transition
 *   duration is a multiple of 100 ms (1 frame at 10 fps) and all motion is
 *   computed per frame from now_ms.
 *   Layers: HERO = the lead leaf (anticipation tuck 100 ms -> eased arc
 *   fall 1000 ms -> impact squash 100 ms -> follow-through scatter fading
 *   300 ms -> rest, then a Bayer crossfade respawn). SUPPORT = 8 ambient
 *   leaves staggered 100 ms apart, capped at 500 ms. TEXTURE = gust lines
 *   drawn with 4x4 Bayer dither density following the eased gust envelope.
 *   One wow moment per 3000 ms cycle; branch, ground and labels hold still
 *   as anchors.
 */
#include "oled_canvas.h"

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (gravity) */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {              /* symmetric swell / settle */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256 - 8;          /* -8..8: rising half sine */
    return ((kso_sin32((uint32_t)(phase & 31)) + 127) * 128) / 127;
}

/* 4x4 Bayer threshold for 1-bit fades: a pixel is on when its threshold is
   below `level` (0..16), so level simulates opacity. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, true);
}

/* Base leaf: a 3x3 blob with a stem, 9 pixels, rotated per leaf. */
static const int8_t LEAF_PX[9][2] = {
    { 0, -2 }, { -1, -1 }, { 0, -1 }, { 1, -1 },
    { -1, 0 }, { 0, 0 }, { 1, 0 },
    { 0, 1 }, { 0, 2 }
};

/* Draw a leaf rotated by `phase` (32 steps = full turn) at dither `level`. */
static void leaf_d(kso_canvas_t *c, int cx, int cy, uint32_t phase, int level) {
    int sn = kso_sin32(phase);
    int cs = kso_sin32(phase + 8u);                  /* quarter turn = cos */
    for (int i = 0; i < 9; i++) {
        int dx = LEAF_PX[i][0];
        int dy = LEAF_PX[i][1];
        int rx = (dx * cs - dy * sn) / 127;
        int ry = (dx * sn + dy * cs) / 127;
        dpx(c, cx + rx, cy + ry, level);
    }
}

#define HERO_CYCLE_MS 3000u

/* HERO: one lead leaf per 3000 ms cycle. Frame 1 anticipates (tucks 1 px up
   into the twig), frames 2..11 fall 1000 ms with ease_in (gravity) along a
   sine arc, frame 12 squashes 1 px on impact, frames 13..15 are follow-
   through (scatter pixels settle and Bayer-fade), frames 16..25 hold, and
   frames 26..29 fade out so the respawn crossfades. */
static void hero_leaf(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % HERO_CYCLE_MS;
    int f = (int)(t / 100u);                  /* 100 ms frames, 0..29 */
    const int bx = 24, by = 14;               /* twig tip */
    const int gx = 40, gy = 110;              /* landing spot on the ground */
    if (f <= 1) {
        /* frame 0 fades in on the branch; frame 1 is the anticipation tuck */
        leaf_d(c, bx, by - f, f == 0 ? 0u : 31u, f == 0 ? 8 : 16);
    } else if (f <= 11) {
        int p = (f - 2) * 256 / 10;           /* 0..230 over 1000 ms */
        int e = ease_in(p);                   /* gravity: slow, then fast */
        int y = by + (gy - by) * e / 256;
        int x = bx + (gx - bx) * p / 256 +
                (kso_sin32((uint32_t)(p / 16)) * 4) / 127;   /* arc */
        leaf_d(c, x, y, (uint32_t)(p / 8) & 31u, 16);
    } else if (f == 12) {
        leaf_d(c, gx, gy + 1, 0u, 16);        /* impact squash, settled flat */
    } else if (f <= 15) {
        leaf_d(c, gx, gy, 0u, 16);            /* follow-through scatter */
        int level = 12 - (f - 13) * 4;        /* Bayer fade over 300 ms */
        dpx(c, gx - 2, gy - 1, level);
        dpx(c, gx + 2, gy - 1, level);
        dpx(c, gx, gy - 2, level);
    } else if (f <= 25) {
        leaf_d(c, gx, gy, 0u, 16);            /* hold: let the eye rest */
    } else {
        leaf_d(c, gx, gy, 0u, 16 - (f - 25) * 4);   /* crossfade out */
    }
}

/* SUPPORT: `count` tumbling leaves falling through [y0,y1). Each leaf's
   clock is delayed 100 ms per index (capped at 500 ms) — the stagger rhythm
   — and sway/tumble periods are quantized to 100 ms multiples. */
static void falling_leaves(kso_canvas_t *c, const kso_state_t *s, int count,
                           int y0, int y1) {
    int span = y1 - y0;
    if (span < 8 || count < 1) return;
    int speed = 2 + (int)s->wpm / 40;         /* px per 100 ms frame */
    for (int i = 0; i < count; i++) {
        uint32_t t = s->now_ms - (uint32_t)(i % 5) * 100u;   /* stagger */
        uint32_t n = (uint32_t)i * 2246822519u + 99u;
        int fall = speed + (int)(n & 1u);
        int y = y0 + (int)(((t / 100u) * (uint32_t)fall + (n >> 10)) %
                           (uint32_t)span);
        int sway = (kso_sin32(t / 500u + (uint32_t)i * 6u) * 5) / 127;
        int x = 6 + (int)(((n >> 4) * 29u) % 52u) + sway;
        leaf_d(c, x, y, (t / 200u + (uint32_t)i * 5u) & 31u, 16);
    }
}

/* TEXTURE: three wavy gust lines. Amplitude and Bayer dither density follow
   an eased 2000 ms gust envelope (ease_in_out swell) plus wpm. */
static void gust_lines(kso_canvas_t *c, const kso_state_t *s, int y0) {
    uint32_t cyc = s->now_ms % 2000u;
    int p = (int)(cyc * 256u / 2000u);
    int half = p < 128 ? p * 2 : (256 - p) * 2;
    int env = ease_in_out(half);              /* 0 -> 256 -> 0 swell */
    int gust = 1 + (int)s->wpm / 30;
    int amp = 2 + gust + env * 2 / 256;
    int level = 6 + env * 8 / 256;            /* dither density 6..14 */
    for (int l = 0; l < 3; l++) {
        int yb = y0 + l * 10;
        uint32_t per = 300u + (uint32_t)l * 100u;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int y = yb + (kso_sin32(s->now_ms / per + (uint32_t)x * 2u +
                                    (uint32_t)l * 11u) * amp) / 64;
            dpx(c, x, y, level);
        }
    }
}

/* Leaf pile along the bottom: one glyph per 6 presses, capped at 24 cells.
   The newest leaf pops 2 px up into place with ease_out over 200 ms after
   the last keypress (follow-through on input). */
static void leaf_pile(kso_canvas_t *c, const kso_state_t *s, uint32_t presses) {
    int pile = (int)(presses / 6u);
    if (pile > 24) pile = 24;
    for (int i = 0; i < pile; i++) {
        int col = i % 8;
        int row = i / 8;
        int x = 5 + col * 7;
        int y = 121 - row * 7;
        if (i == pile - 1 && s->last_press_ms != 0u &&
            s->now_ms >= s->last_press_ms &&
            s->now_ms - s->last_press_ms < 200u) {
            int e = ease_out((int)((s->now_ms - s->last_press_ms) * 256u / 200u));
            y += (256 - e) * 2 / 256;
        }
        leaf_d(c, x, y, (uint32_t)(i * 7u) & 31u, 16);
    }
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "AUTUMN", true);
    kso_line(c, 2, 12, 34, 9, true);                  /* branch */
    kso_line(c, 18, 10, 24, 14, true);               /* twig */
    falling_leaves(c, s, 8, 16, 108);
    hero_leaf(c, s);                                 /* hero draws on top */
    kso_hline(c, 2, 114, 60, true);                 /* ground */
    kso_draw_text(c, 2, 119, "FALL", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    kso_draw_text_centered(c, 32, 2, "LEAVES", true);
    gust_lines(c, s, 18);
    kso_draw_text(c, 2, 62, "P", true);
    draw_u32(c, 10, 62, total);
    kso_hline(c, 2, 124, 60, true);
    leaf_pile(c, s, total);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
