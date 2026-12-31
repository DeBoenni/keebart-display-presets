// Animation: balanced
/*
 * PoC 21 — "Autumn" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. Leaf fall speed
 * and gust strength scale with wpm; the leaf pile on the right grows with
 * total keypresses.
 *
 * Left:  tumbling leaf glyphs spiral down from a branch at the top, swaying
 *        sideways on a slow sine.
 * Right: horizontal gust lines ripple across the upper half above a leaf
 *        pile that grows with total keypresses, with a press counter.
 */
#include "oled_canvas.h"

/* Base leaf: a 3x3 blob with a stem, 9 pixels, rotated per leaf. */
static const int8_t LEAF_PX[9][2] = {
    { 0, -2 }, { -1, -1 }, { 0, -1 }, { 1, -1 },
    { -1, 0 }, { 0, 0 }, { 1, 0 },
    { 0, 1 }, { 0, 2 }
};

/* Draw a leaf rotated by `phase` (32 steps = full turn). */
static void leaf(kso_canvas_t *c, int cx, int cy, uint32_t phase) {
    int sn = kso_sin32(phase);
    int cs = kso_sin32(phase + 8u);                  /* quarter turn = cos */
    for (int i = 0; i < 9; i++) {
        int dx = LEAF_PX[i][0];
        int dy = LEAF_PX[i][1];
        int rx = (dx * cs - dy * sn) / 127;
        int ry = (dx * sn + dy * cs) / 127;
        kso_px(c, cx + rx, cy + ry, true);
    }
}

/* `count` tumbling leaves falling through [y0,y1). */
static void falling_leaves(kso_canvas_t *c, const kso_state_t *s, int count,
                           int y0, int y1) {
    int span = y1 - y0;
    if (span < 8 || count < 1) return;
    uint32_t tick = s->now_ms / 60u;
    int speed = 1 + (int)s->wpm / 50;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 99u;
        int fall = speed + (int)(n & 1u);
        int y = y0 + (int)((tick * (uint32_t)fall + (n >> 10)) % (uint32_t)span);
        int sway = (kso_sin32(s->now_ms / 480u + (uint32_t)i * 6u) * 5) / 127;
        int x = 6 + (int)(((n >> 4) * 29u) % 52u) + sway;
        leaf(c, x, y, (s->now_ms / 140u + (uint32_t)i * 5u) & 31u);
    }
}

/* Three wavy gust lines; amplitude follows wpm. */
static void gust_lines(kso_canvas_t *c, const kso_state_t *s, int y0) {
    int gust = 1 + (int)s->wpm / 30;
    for (int l = 0; l < 3; l++) {
        int yb = y0 + l * 10;
        uint32_t per = 260u + (uint32_t)l * 90u;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int y = yb + (kso_sin32(s->now_ms / per + (uint32_t)x * 2u +
                                    (uint32_t)l * 11u) * (2 + gust)) / 64;
            kso_px(c, x, y, true);
        }
    }
}

/* Leaf pile along the bottom: one glyph per 6 presses, capped at 24 cells. */
static void leaf_pile(kso_canvas_t *c, uint32_t presses) {
    int pile = (int)(presses / 6u);
    if (pile > 24) pile = 24;
    for (int i = 0; i < pile; i++) {
        int col = i % 8;
        int row = i / 8;
        leaf(c, 5 + col * 7, 121 - row * 7, (uint32_t)(i * 7u) & 31u);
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
    leaf_pile(c, total);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
