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
 *
 * Motion: all beat timers quantized to 100 ms (25 segments per frame on
 * the left, one scroll step per frame on the right; order cycle 8000 ms).
 * Hero: the growing dragon head (left) / the scrolling fold-bit window
 * (right). Support: readouts, order pips. Texture: frame border.
 * Each order change is the one "wow" beat: the new polyline fades in over
 * 100 ms via Bayer dither (eased entrance), the head dot pulls back 1 px
 * during the 100 ms before the change (anticipation), and the active order
 * pip pops with ease-out-back for 200 ms after the change (follow-through).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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
    uint32_t k = ((now / 100u) * 25u) % total;  /* 25 segments per 100 ms frame */
    uint32_t age = now % 8000u;                 /* time since the order changed */
    int step = (d >= 12) ? 1 : 2;
    int x = 32, y = 100, h = 0;
    uint32_t i;
    /* Eased entrance: the first 100 ms after an order change fades the
     * whole polyline in via Bayer dither. */
    int level = age < 100u ? 2 + (int)(age * 14u / 100u) : 16;
    int ldx = 0, ldy = 0;        /* last segment direction */
    kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 32, 2, "DRAGON", true);
    kso_draw_text(c, 2, 116, "ORD", true);
    draw_u32(c, 24, 116, (uint32_t)d);
    for (i = 1u; i <= k; i++) {
        int nx, ny;
        h = fold_left(i) ? (h + 1) & 3 : (h + 3) & 3;
        nx = x + DX[h] * step;
        ny = y + DY[h] * step;
        if (level >= 16) kso_line(c, x, y, nx, ny, true);
        else kmo_line_d(c, x, y, nx, ny, level);
        ldx = DX[h];
        ldy = DY[h];
        x = nx;
        y = ny;
    }
    /* Head dot; anticipation: 100 ms pull-back before the order changes. */
    int hx = x, hy = y;
    if (age >= 7900u && k > 0u) { hx -= ldx * step; hy -= ldy * step; }
    kso_fill_circle(c, hx, hy, 2, true);        /* head */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int d = order_of(now);
    uint32_t total = 1u << d;
    uint32_t k = ((now / 100u) * 25u) % total;
    uint32_t base = (now / 100u) % total;     /* scrolling fold-bit window */
    uint32_t age = now % 8000u;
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
    /* order pips for 8..13; the active pip pops with ease-out-back for
     * 200 ms after each order change (follow-through). */
    int pop = 0;
    if (age < 200u) {
        pop = (1000 - kmo_ease_out_back(age, 200u)) * 2 / 1000;
        if (pop < 0) pop = 0;
    }
    for (i = 0; i < 6; i++) {
        int x = 4 + i * 10;
        if (i == d - 8) kso_fill_rect(c, x, 116 - pop, 8, 8, true);
        else kso_rect(c, x, 116, 8, 8, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
