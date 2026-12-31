// Animation: balanced
/*
 * PoC 71 — "Dragon Curve" (OLED 64x128, Sofle Choc Pro).
 *
 * Heighway dragon built from the paper-folding bit test, in the turtle
 * drawing style of TurtleAnimations legacy/ and core/fractal_engine.py:
 * for i = 1..2^d-1 the fold bit ((i & -i) << 1) & i chooses a left or right
 * quarter turn, and each i draws one step of the polyline. The order cycles
 * 8..13 with now_ms and the polyline is drawn progressively.
 * Left:  the dragon polyline growing from the lower middle of the panel,
 *         with the order label and a head dot.
 * Right: eight scrolling rows of fold bits drawn as pixels, plus order,
 *         segment and total readouts and order pips.
 */
#include "oled_canvas.h"

/* Quarter-turn directions: 0=E, 1=N, 2=W, 3=S (y grows down). */
static const int8_t DX[4] = {1, 0, -1, 0};
static const int8_t DY[4] = {0, -1, 0, 1};

/* Paper-folding bit: nonzero -> left quarter turn. */
static int fold_left(uint32_t i) {
    uint32_t low = i & (~i + 1u);      /* i & -i */
    return ((low << 1) & i) != 0u;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static int order_of(uint32_t now) {
    return 8 + (int)((now / 8000u) % 6u);   /* cycles 8..13 */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int d = order_of(now);
    uint32_t total = 1u << d;
    uint32_t k = (now / 4u) % total;         /* segments drawn so far */
    int step = (d >= 12) ? 1 : 2;
    int x = 32, y = 100, h = 0;
    uint32_t i;
    kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 32, 2, "DRAGON", true);
    kso_draw_text(c, 2, 116, "ORD", true);
    draw_u32(c, 24, 116, (uint32_t)d);
    for (i = 1u; i <= k; i++) {
        int nx, ny;
        h = fold_left(i) ? (h + 1) & 3 : (h + 3) & 3;
        nx = x + DX[h] * step;
        ny = y + DY[h] * step;
        kso_line(c, x, y, nx, ny, true);
        x = nx;
        y = ny;
    }
    kso_fill_circle(c, x, y, 2, true);        /* head */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int d = order_of(now);
    uint32_t total = 1u << d;
    uint32_t k = (now / 4u) % total;
    uint32_t base = (now / 48u) % total;     /* scrolling fold-bit window */
    int r, col, i;
    kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 32, 2, "FOLD BITS", true);
    kso_hline(c, 2, 12, 60, true);
    for (r = 0; r < 8; r++) {
        for (col = 0; col < 64; col++) {
            uint32_t bidx = (base + (uint32_t)(r * 64 + col)) % total;
            if (fold_left(bidx)) kso_px(c, col, 16 + r * 8, true);
        }
    }
    kso_draw_text(c, 2, 80, "ORD", true);
    draw_u32(c, 24, 80, (uint32_t)d);
    kso_draw_text(c, 2, 92, "SEG", true);
    draw_u32(c, 24, 92, k);
    kso_draw_text(c, 2, 104, "TOT", true);
    draw_u32(c, 24, 104, total);
    /* order pips for 8..13 */
    for (i = 0; i < 6; i++) {
        int x = 4 + i * 10;
        if (i == d - 8) kso_fill_rect(c, x, 116, 8, 8, true);
        else kso_rect(c, x, 116, 8, 8, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
