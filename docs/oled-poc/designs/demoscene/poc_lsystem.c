// Animation: balanced
/*
 * PoC 70 — "L-System Plant" (OLED 64x128, Sofle Choc Pro).
 *
 * Fractal-plant L-system grown with integer turtle steps, inspired by
 * TurtleAnimations core/fractal_engine.py (l_system / draw_l_system):
 * axiom X, X -> F+[[X]-X]-F[-FX]+X, F -> FF, turn 25 deg. The depth cycles
 * 2..4 with now_ms, the plant grows progressively, and the root heading sways
 * (rotation phase, one full sway period = 32*20 = 640 ms) so the plant
 * visibly rotates within any 300 ms window. The expansion is
 * walked recursively twice per frame with zero stored state: pass 1 takes
 * the bounding box, pass 2 auto-fits scale/offset and draws the first k
 * segments, so the plant always stays on the panel while it grows.
 * Left:  the growing plant, auto-fitted into the panel, with a tip dot.
 * Right: depth, drawn/total segment count, rule label, angle and a
 *         progress bar for the current growth cycle.
 */
#include "oled_canvas.h"

#define TURN 18    /* 25 deg in 1/256-circle units (18 * 360 / 256 = 25.3) */

/* Total segments per depth: F(d) = 2*F(d-1) + 3*X(d-1), X(d) = 4*X(d-1). */
static const uint16_t segtot[5] = {0u, 3u, 18u, 84u, 360u};

/* Recursive-walk state (tiny, reset per pass). */
static int walk_draw;        /* 0 = bbox pass, 1 = draw pass */
static kso_canvas_t *walk_c;
static int32_t bminx, bmaxx, bminy, bmaxy;
static int draw_limit, drawn;
static int g_step, g_ox, g_oy, g_tx, g_ty;

/* Sine at 1/256-circle resolution, linear-interpolated from kso_sin32. */
static int sin256(uint32_t p) {
    int i, f, a, b;
    p &= 255u;
    i = (int)(p >> 3);
    f = (int)(p & 7u);
    a = kso_sin32((uint32_t)i);
    b = kso_sin32((uint32_t)(i + 1));
    return a + (b - a) * f / 8;
}

/* One turtle step of heading h: update bbox or draw, then advance position. */
static void step_seg(int *x, int *y, int h) {
    int dx = sin256((uint32_t)(h + 64u));    /* cos, in 1/127 units */
    int dy = -sin256((uint32_t)h);            /* -sin, y grows down */
    if (walk_draw == 0) {
        *x += dx;
        *y += dy;
        if (*x < bminx) bminx = *x;
        if (*x > bmaxx) bmaxx = *x;
        if (*y < bminy) bminy = *y;
        if (*y > bmaxy) bmaxy = *y;
    } else {
        if (drawn < draw_limit) {
            int sx = g_ox + *x * g_step / 127;
            int sy = g_oy + *y * g_step / 127;
            int nx = g_ox + (*x + dx) * g_step / 127;
            int ny = g_oy + (*y + dy) * g_step / 127;
            kso_line(walk_c, sx, sy, nx, ny, true);
            g_tx = nx;
            g_ty = ny;
            drawn++;
        }
        *x += dx;
        *y += dy;
    }
}

/* Walk of F expanded d times: F -> FF, base case draws one step. */
static void gen_f(int d, int *x, int *y, int *h) {
    if (d > 0) {
        gen_f(d - 1, x, y, h);
        gen_f(d - 1, x, y, h);
        return;
    }
    step_seg(x, y, *h);
}

/* Walk of X expanded d times: X -> F+[[X]-X]-F[-FX]+X. */
static void gen_x(int d, int *x, int *y, int *h) {
    int d1, p1x, p1y, p1h, p2x, p2y, p2h, p3x, p3y, p3h;
    if (d <= 0) return;
    d1 = d - 1;
    gen_f(d1, x, y, h);                 /* F */
    *h += TURN;                        /* + */
    p1x = *x; p1y = *y; p1h = *h;      /* [ */
    p2x = *x; p2y = *y; p2h = *h;      /* [ */
    gen_x(d1, x, y, h);                /* X */
    *x = p2x; *y = p2y; *h = p2h;      /* ] */
    *h -= TURN;                        /* - */
    gen_x(d1, x, y, h);                /* X */
    *x = p1x; *y = p1y; *h = p1h;      /* ] */
    *h -= TURN;                        /* - */
    gen_f(d1, x, y, h);                /* F */
    p3x = *x; p3y = *y; p3h = *h;      /* [ */
    *h -= TURN;                        /* - */
    gen_f(d1, x, y, h);                /* F */
    gen_x(d1, x, y, h);                /* X */
    *x = p3x; *y = p3y; *h = p3h;      /* ] */
    *h += TURN;                        /* + */
    gen_x(d1, x, y, h);                /* X */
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

static int depth_of(uint32_t now) {
    return 2 + (int)((now / 3000u) % 3u);
}

static int grown_of(uint32_t now, int total) {
    return total * (int)(now % 3000u) / 3000;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int depth = depth_of(now);
    int total = segtot[depth];
    int k = grown_of(now, total);
    int x, y, h, step;
    /* rotation phase: root heading oscillates by +/-10/256 turn (~14 deg);
     * phase = now/20 advances 15 of 32 steps per 300 ms, so the sway value
     * always changes within 300 ms */
    int sway = (kso_sin32(now / 20u) * 10) / 127;
    /* pass 1: bounding box of the full plant, in direction units */
    walk_draw = 0;
    bminx = 0; bmaxx = 0; bminy = 0; bmaxy = 0;
    x = 0; y = 0; h = 64 + sway;        /* root at origin, heading up + sway */
    gen_x(depth, &x, &y, &h);
    if (bmaxx <= bminx) bmaxx = bminx + 1;
    if (bmaxy <= bminy) bmaxy = bminy + 1;
    /* fit into 58 x 104 px, keep step in 1..16 */
    step = 58 * 127 / (int)(bmaxx - bminx);
    if (104 * 127 / (int)(bmaxy - bminy) < step) step = 104 * 127 / (int)(bmaxy - bminy);
    if (step < 1) step = 1;
    if (step > 16) step = 16;
    g_step = step;
    g_ox = 32 - (int)(((bminx + bmaxx) * step) / 254);
    g_oy = 122 - (int)((bmaxy * step) / 127);
    /* pass 2: draw the first k segments */
    walk_draw = 1;
    walk_c = c;
    draw_limit = k;
    drawn = 0;
    g_tx = g_ox;
    g_ty = g_oy;
    x = 0; y = 0; h = 64 + sway;
    gen_x(depth, &x, &y, &h);
    kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 26, 2, "PLANT", true);
    kso_draw_text(c, 48, 2, "D", true);
    draw_u32(c, 56, 2, (uint32_t)depth);
    kso_hline(c, 1, 124, 62, true);
    kso_fill_circle(c, g_tx, g_ty, 2, true);   /* growing tip */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int depth = depth_of(now);
    int total = segtot[depth];
    int k = grown_of(now, total);
    int fw, i;
    kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 32, 2, "L-SYSTEM", true);
    kso_hline(c, 2, 12, 60, true);
    kso_draw_text(c, 2, 16, "DEPTH", true);
    draw_u32(c, 38, 16, (uint32_t)depth);
    kso_draw_text(c, 2, 28, "SEG", true);
    draw_u32(c, 24, 28, (uint32_t)k);
    kso_draw_text(c, 2, 38, "TOT", true);
    draw_u32(c, 24, 38, (uint32_t)total);
    kso_draw_text(c, 2, 50, "X->F+[[X]", true);
    kso_draw_text(c, 2, 60, "-X]-F[-FX]", true);
    kso_draw_text(c, 2, 70, "+X F->FF", true);
    kso_draw_text(c, 2, 82, "ANG 25", true);
    /* growth progress bar for the current 3 s cycle */
    kso_rect(c, 2, 94, 60, 9, true);
    fw = 58 * k / total;
    if (fw > 0) kso_fill_rect(c, 3, 95, fw, 7, true);
    /* depth pips for 2..4 */
    for (i = 0; i < 3; i++) {
        if (i == depth - 2) kso_fill_rect(c, 8 + i * 16, 112, 12, 8, true);
        else kso_rect(c, 8 + i * 16, 112, 12, 8, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
