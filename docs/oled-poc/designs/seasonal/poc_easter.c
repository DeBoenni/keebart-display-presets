// Animation: balanced
/*
 * PoC 81 — "Easter Scene" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. A bunny sprite hops along a ground line (ping-pong x,
 * parabolic hop y, both pure functions of now_ms) past three decorated
 * eggs: ovals with a zigzag band. Right half is the scoreboard: an
 * EASTER marquee in a narrow scrolling window, the eggs-found count as big
 * digits and a row of egg icons that fill in.
 *
 * Left:  ground line, grass, drifting clouds, three zigzag-banded eggs,
 *        one hopping bunny sprite (kso_blit_mask, eye carved out).
 * Right: EASTER marquee, EGGS big count, eight egg icons with filled = found.
 *
 * Inspired by TurtleAnimations physics/forces.py (gravity bounce for the
 * hop) and legacy/starburst_orbit.py (hashed orbital offsets for clouds).
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the bunny hop, 800 ms per hop — 100 ms crouch dip (anticipation),
 *            then a 300 ms ease_out rise and a 300 ms ease_in fall (gravity
 *            arc), x advancing on ease_in_out; a dithered dust puff settles
 *            for 100 ms after each landing (follow-through).
 *   SUPPORT: egg icons fill one per 3000 ms (inherent stagger); the newest
 *            icon pops a Bayer-dithered ring that fades over 300 ms.
 *   TEXTURE: clouds drift on a continuous loop with Bayer-dithered edge
 *            fades so they dissolve at the wrap instead of popping.
 *   Anchor:  eggs, grass and ground hold still (restraint).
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

/* Bunny sprite, 12x11, row-major MSB-first. */
static const uint8_t BUNNY[22] = {
    0x61, 0x80,  0x61, 0x80,  0x61, 0x80,
    0xFE, 0xC0,  0xFE, 0xE0,  0xFE, 0xE0,
    0x3F, 0xC0,  0xFE, 0xE0,  0xFE, 0xE0,
    0x3F, 0xC0,  0x1F, 0x80
};

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    return n ^ (n >> 16);
}

static void draw_big3(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

/* Half-width of an egg row, j = 0 (top) .. 11 (bottom); egg tapers at top. */
static int egg_hw(int j) {
    int dy = j - 11;                                 /* -11..0 */
    int hw = (121 - dy * dy) * 4 / 121;               /* 0..4 */
    if (dy < -5 && hw > 0) hw = hw * 3 / 4;           /* narrower top */
    return hw;
}

/* Egg outline with a zigzag band across the middle, top row at top_y. */
static void egg_draw(kso_canvas_t *c, int cx, int top_y) {
    for (int j = 0; j < 12; j++) {
        int hw = egg_hw(j);
        int y = top_y + j;
        if (hw == 0) {
            kso_px(c, cx, y, true);
        } else {
            kso_px(c, cx - hw, y, true);
            kso_px(c, cx + hw, y, true);
        }
    }
    for (int k = -4; k <= 4; k++) {
        int j = 5 + ((k & 1) ? 1 : -1);               /* zigzag rows 4 and 6 */
        if (k < -egg_hw(j) || k > egg_hw(j)) continue;
        kso_px(c, cx + k, top_y + j, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* ground + grass (static anchor) */
    kso_hline(c, 0, 112, 64, true);
    for (uint32_t g = 0; g < 8u; g++) {
        uint32_t h = hash32(g * 23u + 9u);
        int gx = 2 + (int)(h % 60u);
        kso_vline(c, gx, 109, 3, true);
    }

    /* two drifting clouds; Bayer-dithered edge fades soften the wrap */
    for (uint32_t cl = 0; cl < 2u; cl++) {
        uint32_t h = hash32(cl * 41u + 17u);
        int cx = (int)((t / 400u + (h & 0xFFu)) % 76u) - 6;
        int cy = 12 + (int)((h >> 8) % 10u);
        int level = 16;
        if (cx < 4) level = (cx + 6) * 2;
        else if (cx > 56) level = (70 - cx) * 2;
        if (level > 16) level = 16;
        dpx(c, cx, cy, level);
        dpx(c, cx + 1, cy, level);
        dpx(c, cx + 2, cy, level);
        dpx(c, cx + 1, cy - 1, level);
    }

    /* three decorated eggs on the ground (static anchor) */
    egg_draw(c, 14, 100);
    egg_draw(c, 32, 100);
    egg_draw(c, 50, 100);

    /* hopping bunny: 800 ms hop cycle with anticipation crouch, eased
     * gravity arc, eased x travel, and a landing dust puff */
    uint32_t ph = t % 800u;
    int k = (int)((t / 800u) % 10u);
    int e = 0;
    if (ph >= 100u && ph < 700u)
        e = ease_in_out((int)((ph - 100u) * 256u / 600u)) / 25;   /* 0..10 px */
    else if (ph >= 700u)
        e = 10;
    int p = k < 5 ? k * 10 + e : 50 - ((k - 5) * 10 + e);
    int bx = 2 + p;                                     /* 2..52 ping-pong */

    int hop = 0;
    if (ph >= 100u && ph < 400u)
        hop = (ease_out((int)((ph - 100u) * 256u / 300u)) * 14) / 256;
    else if (ph >= 400u && ph < 700u)
        hop = 14 - (ease_in((int)((ph - 400u) * 256u / 300u)) * 14) / 256;
    int by = 101 - hop;
    if (ph < 100u) by = 102;                            /* anticipation crouch */

    kso_blit_mask(c, bx, by, 12, 11, BUNNY, true);
    kso_fill_rect(c, bx + 8, by + 4, 2, 2, false);   /* eye */

    /* follow-through: dithered dust puff settles for 100 ms after landing */
    if (ph >= 700u) {
        int dp = ease_out((int)((ph - 700u) * 256u / 100u));
        int level = 16 - (dp * 16) / 256;
        dpx(c, bx - 2 - dp / 64, 111, level);
        dpx(c, bx + 13 + dp / 64, 111, level);
        dpx(c, bx + 5, 112 - dp / 128, level);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = s->left_presses + s->right_presses;
    if (total < s->left_presses) total = 0xFFFFFFFFu;
    uint32_t found = (t / 3000u + total) % 8u;
    uint32_t age = t % 3000u;

    /* EASTER scrolls in a 28px window (text is 35px wide) */
    kso_draw_marquee_centered(c, 18, 28, 6, "EASTER", t, true);
    kso_draw_text_centered(c, 32, 24, "EGGS", true);
    draw_big3(c, 32, 36, found);

    /* egg icons: filled ones are the eggs found (one new fill per 3000 ms) */
    kso_hline(c, 2, 118, 60, true);
    for (uint32_t e = 0; e < 8u; e++) {
        int ex = 6 + (int)e * 7;
        ring(c, ex, 110, 4, true);
        if (e < found) kso_fill_circle(c, ex, 110, 2, true);
    }

    /* follow-through: the newest icon pops a dithered ring, fading 300 ms */
    if (found > 0u && age < 300u) {
        int level = 16 - (int)(age * 16u / 300u);
        int px = 6 + ((int)found - 1) * 7;
        dpx(c, px - 5, 110, level);
        dpx(c, px + 5, 110, level);
        dpx(c, px, 105, level);
        dpx(c, px, 115, level);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
