// Animation: always
/*
 * PoC 44 — "Micromouse" (OLED 64x128, Sofle Choc Pro).
 *
 * An 8x8 maze whose walls come from hash32(seed, x, y, side); every
 * 10240 ms the seed advances and a fresh maze is generated. The mouse
 * solves it along a square-spiral route: at now_ms it sits on spiral
 * step (now_ms % 10240) / 160, leaving a dot in every visited cell.
 * All walls on the spiral route are carved open, so the mouse never
 * crosses a wall. Closed-form in now_ms; no statics.
 *
 * Left:  maze grid with walls, spiral solution dots, mouse, progress bar.
 * Right: VISITED count in big digits, progress bar, legend, cycle number.
 *
 * Inspired by legacy/arc_weave.py (woven line mazes) from the
 * TurtleAnimations reference repo.
 *
 * Motion: the mouse hops cell-to-cell with ease_in_out plus a 2 px
 *   perpendicular sine arc (organic, not robotic grid jumps). Hero = mouse,
 *   support = progress bar easing within each step (ease_out), texture =
 *   maze walls. Follow-through: the newest visited dot fades in over
 *   100 ms via Bayer dither. Cycle 12800 ms / step 200 ms (64 steps),
 *   all multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (bar fills, dot settles). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; symmetric ease (cell-to-cell hops). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256 + 8));   /* cos: 127 -> -127 */
    return 128 - (c * 128) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define MAZE_N 8
#define CELL 7
#define OX 4
#define OY 6
#define CYCLE_MS 12800u   /* 64 steps x 200 ms, quantized */
#define STEP_MS 200u

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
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

/* Up to 3 digits, 5x7 font scaled 3x, centered at cx, leading zeros hidden. */
static void draw_big(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4];
    n[0] = (char)('0' + (v / 100u) % 10u);
    n[1] = (char)('0' + (v / 10u) % 10u);
    n[2] = (char)('0' + v % 10u);
    n[3] = '\0';
    const char *start = n;
    if (n[0] == '0') start++;
    if (start[0] == '0' && start[1] != '\0') start++;
    int w = kso_text_width(start);
    for (const char *p = start; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - start) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

/* Cell visited at spiral step p (p in 0..63), square spiral from (0,0). */
static void spiral_cell(int p, int *cx, int *cy) {
    int r = 0, cum = 0;
    while (r < 3 && p >= cum + 4 * (MAZE_N - 1 - 2 * r)) {
        cum += 4 * (MAZE_N - 1 - 2 * r);
        r++;
    }
    int d = MAZE_N - 1 - 2 * r;   /* steps per side, always >= 1 */
    int q = p - cum;
    int s = q / d;
    int o = q % d;
    int lo = r, hi = MAZE_N - 1 - r;
    if (s == 0)      { *cx = lo + o; *cy = lo; }
    else if (s == 1) { *cx = hi;     *cy = lo + o; }
    else if (s == 2) { *cx = hi - o; *cy = hi; }
    else             { *cx = lo;     *cy = hi - o; }
}

static int wall_e(uint32_t seed, int x, int y) {
    return (int)(hash32(seed ^ ((uint32_t)x * 131u + (uint32_t)y * 17u + 0xE0u)) & 1u);
}

static int wall_s(uint32_t seed, int x, int y) {
    return (int)(hash32(seed ^ ((uint32_t)x * 131u + (uint32_t)y * 17u + 0x50u)) & 1u);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t seed = now / CYCLE_MS;
    int step = (int)((now % CYCLE_MS) / STEP_MS);   /* 0..63 */

    /* grid lines; internal segments only where a wall exists */
    for (int v = 0; v <= MAZE_N; v++) {
        int X = OX + v * CELL;
        if (v == 0 || v == MAZE_N) {
            kso_vline(c, X, OY, MAZE_N * CELL + 1, true);
            continue;
        }
        for (int y = 0; y < MAZE_N; y++) {
            if (wall_e(seed, v - 1, y)) kso_vline(c, X, OY + y * CELL, CELL, true);
        }
    }
    for (int h = 0; h <= MAZE_N; h++) {
        int Y = OY + h * CELL;
        if (h == 0 || h == MAZE_N) {
            kso_hline(c, OX, Y, MAZE_N * CELL + 1, true);
            continue;
        }
        for (int x = 0; x < MAZE_N; x++) {
            if (wall_s(seed, x, h - 1)) kso_hline(c, OX + x * CELL, Y, CELL, true);
        }
    }

    /* carve the spiral route open */
    for (int p = 0; p < MAZE_N * MAZE_N - 1; p++) {
        int x1, y1, x2, y2;
        spiral_cell(p, &x1, &y1);
        spiral_cell(p + 1, &x2, &y2);
        if (y1 == y2) {
            int v = x1 > x2 ? x1 : x2;
            kso_vline(c, OX + v * CELL, OY + y1 * CELL, CELL, false);
        } else {
            int h = y1 > y2 ? y1 : y2;
            kso_hline(c, OX + x1 * CELL, OY + h * CELL, CELL, false);
        }
    }

    /* visited dots + the mouse itself */
    for (int p = 0; p <= step; p++) {
        int x, y;
        spiral_cell(p, &x, &y);
        if (p == step) {
            /* follow-through: newest dot fades in over 100 ms (Bayer) */
            uint32_t age = now % STEP_MS;
            dither_px(c, OX + x * CELL + 3, OY + y * CELL + 3,
                      age < 100u ? (int)(age * 16u / 100u) : 16);
        } else {
            kso_px(c, OX + x * CELL + 3, OY + y * CELL + 3, true);
        }
    }
    /* mouse: eased hop from the previous cell with a 2 px perpendicular arc */
    int mx, my, qx, qy;
    spiral_cell(step, &mx, &my);
    spiral_cell(step > 0 ? step - 1 : 0, &qx, &qy);
    int fr = (int)((now % STEP_MS) * 256u / STEP_MS);
    int e = ease_in_out(fr);
    int hx = OX + (qx + (mx - qx) * e / 256) * CELL + 3;
    int hy = OY + (qy + (my - qy) * e / 256) * CELL + 3;
    int ddx = mx - qx, ddy = my - qy;
    int bump = kso_sin32((uint32_t)(fr / 16)) * 2 / 127;   /* 0..2..0 px */
    if (ddx != 0) hy += bump;
    else if (ddy != 0) hx += bump;
    kso_fill_rect(c, hx - 2, hy - 2, CELL - 2, CELL - 2, true);
    kso_px(c, hx, hy - 1, false);

    /* progress bar + cycle under the maze */
    int base = OY + MAZE_N * CELL;
    kso_draw_text(c, OX, base + 6, "SOLVING", true);
    kso_rect(c, OX, base + 17, MAZE_N * CELL, 8, true);
    /* progress eases within each step (ease_out) instead of jumping per cell */
    int e2 = ease_out((int)((now % STEP_MS) * 256u / STEP_MS));
    int fw = (MAZE_N * CELL - 2) * (step * 256 + e2) / (MAZE_N * MAZE_N * 256);
    if (fw > 0) kso_fill_rect(c, OX + 1, base + 18, fw, 6, true);
    kso_draw_text(c, OX, 100, "CYC", true);
    draw_u32(c, OX + 24, 100, seed % 100u);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t seed = now / CYCLE_MS;
    int visited = (int)((now % CYCLE_MS) / STEP_MS) + 1;   /* 1..64 */

    kso_draw_text_centered(c, 32, 4, "MOUSE", true);
    kso_draw_text(c, 2, 20, "VISITED", true);
    draw_big(c, 32, 30, (uint32_t)visited);

    kso_rect(c, 4, 58, 56, 9, true);
    int fw = 54 * visited / 64;
    if (fw > 0) kso_fill_rect(c, 5, 59, fw, 7, true);
    kso_draw_text(c, 2, 72, "OF 64 CELLS", true);

    kso_hline(c, 4, 84, 56, true);
    /* legend */
    kso_vline(c, 8, 92, 7, true);
    kso_draw_text(c, 18, 92, "WALL", true);
    kso_fill_rect(c, 6, 102, 5, 5, true);
    kso_draw_text(c, 18, 104, "MOUSE", true);
    kso_px(c, 8, 118, true);
    kso_draw_text(c, 18, 118, "PATH", true);

    kso_draw_text(c, 40, 20, "CYC", true);
    draw_u32(c, 40, 30, seed % 100u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
