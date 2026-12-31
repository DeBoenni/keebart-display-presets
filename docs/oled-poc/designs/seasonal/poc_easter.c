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
 */
#include "oled_canvas.h"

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

    /* ground + grass */
    kso_hline(c, 0, 112, 64, true);
    for (uint32_t g = 0; g < 8u; g++) {
        uint32_t h = hash32(g * 23u + 9u);
        int gx = 2 + (int)(h % 60u);
        kso_vline(c, gx, 109, 3, true);
    }

    /* two drifting clouds */
    for (uint32_t cl = 0; cl < 2u; cl++) {
        uint32_t h = hash32(cl * 41u + 17u);
        int cx = (int)((t / 400u + (h & 0xFFu)) % 76u) - 6;
        int cy = 12 + (int)((h >> 8) % 10u);
        kso_px(c, cx, cy, true);
        kso_px(c, cx + 1, cy, true);
        kso_px(c, cx + 2, cy, true);
        kso_px(c, cx + 1, cy - 1, true);
    }

    /* three decorated eggs on the ground */
    egg_draw(c, 14, 100);
    egg_draw(c, 32, 100);
    egg_draw(c, 50, 100);

    /* hopping bunny: ping-pong x, parabolic hop y */
    uint32_t period = 4200u;
    uint32_t ph = t % period;
    int bx = 2 + (int)(ph * 50u / period);            /* 2..52 */
    uint32_t u = ph * 1000u / period;                /* 0..999 */
    int hop = (int)(4u * 16u * u * (1000u - u) / 1000000u);
    int by = 101 - hop;
    kso_blit_mask(c, bx, by, 12, 11, BUNNY, true);
    kso_fill_rect(c, bx + 8, by + 4, 2, 2, false);   /* eye */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = s->left_presses + s->right_presses;
    if (total < s->left_presses) total = 0xFFFFFFFFu;
    uint32_t found = (t / 3000u + total) % 8u;

    /* EASTER scrolls in a 28px window (text is 35px wide) */
    kso_draw_marquee_centered(c, 18, 28, 6, "EASTER", t, true);
    kso_draw_text_centered(c, 32, 24, "EGGS", true);
    draw_big3(c, 32, 36, found);

    /* egg icons: filled ones are the eggs found */
    kso_hline(c, 2, 118, 60, true);
    for (uint32_t e = 0; e < 8u; e++) {
        int ex = 6 + (int)e * 7;
        ring(c, ex, 110, 4, true);
        if (e < found) kso_fill_circle(c, ex, 110, 2, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
