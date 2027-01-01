// Animation: always
/*
 * PoC 11 — "Tetris" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a 10x20 well. One piece at a time falls on a 200 ms tick, and
 * all four rotations of the seven shapes come from a single 4x4 base mask.
 * Full rows collapse with a shift loop; the board is rebuilt from the tick.
 *
 * Left:  the well, the settled stack, the falling piece.
 * Right: next-piece preview, score, level, gravity meter.
 *
 * Motion: the falling piece accelerates into each row (ease_in = gravity)
 *   via sub-tick render interpolation instead of stepping linearly, and the
 *   next-piece preview fades in over 100 ms after each spawn (Bayer +
 *   ease_out) as follow-through. Hero = falling piece, support = stack,
 *   texture = well. Gravity tick quantized to 200 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (preview fade-in). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; accelerate away (gravity fall). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ordered-dither filled rect (Bayer fade for 1-bit "opacity"). */
static void dither_fill(kso_canvas_t *c, int x, int y, int w, int h, int level) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            dither_px(c, x + i, y + j, level);
}

#define WELL_W   10
#define WELL_H   20
#define CELL_W   6
#define WELL_X   2
#define WELL_Y   4
#define FULL_ROW 0x3FF
#define NO_TICK  0xFFFFFFFFu

/* Base masks of the seven tetrominoes, 4x4 box, bit = row * 4 + col. */
static const uint16_t SHAPES[7] = {
    0x000Fu,  /* I */
    0x0660u,  /* O */
    0x0071u,  /* J */
    0x0074u,  /* L */
    0x0036u,  /* S */
    0x0027u,  /* T */
    0x0063u   /* Z */
};

static uint16_t rows[WELL_H];      /* settled cells, bit x = column */
static uint32_t last_tick = NO_TICK;
static int8_t   piece_prev_y;      /* motion: sub-tick fall interpolation */
static uint32_t spawn_tick;        /* motion: preview fade-in timing */
static uint32_t score;
static uint16_t lines;
static uint8_t piece, next_piece, spin;
static int8_t piece_x, piece_y;

/* Multiplicative mix, used to pick pieces and stack heights. */
static uint32_t mix32(uint32_t v) {
    v ^= v >> 15;
    v *= 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return v;
}

/* Quarter turn clockwise: the cell at (r,c) moves to (c,3-r). */
static uint16_t rotate4(uint16_t m) {
    uint16_t out = 0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if ((m & (uint16_t)(1u << (r * 4 + c))) != 0u)
                out = (uint16_t)(out | (uint16_t)(1u << (c * 4 + (3 - r))));
    return out;
}

static uint16_t mask_of(int shape, int turns) {
    uint16_t m = SHAPES[shape % 7];
    for (int t = 0; t < turns; t++) m = rotate4(m);
    return m;
}

/* True when the mask can sit at (px,py): inside the well and off the stack. */
static bool fits(uint16_t m, int px, int py) {
    for (int i = 0; i < 16; i++) {
        if ((m & (uint16_t)(1u << i)) == 0u) continue;
        int x = px + (i & 3), y = py + (i >> 2);
        if (x < 0 || x >= WELL_W || y >= WELL_H) return false;
        if (y >= 0 && ((rows[y] >> x) & 1) != 0) return false;
    }
    return true;
}

/* Mid-game stack: 4..11 rows from the floor with a ragged edge and one gap. */
static void seed_board(uint32_t tick) {
    for (int y = 0; y < WELL_H; y++) rows[y] = 0;
    int top = WELL_H - 4 - (int)(mix32(tick) % 8u);
    for (int y = top; y < WELL_H; y++) {
        uint32_t h = mix32(tick * 31u + (uint32_t)y);
        rows[y] = (uint16_t)((FULL_ROW >> (h % 5u)) & (uint16_t)~(1u << ((h >> 6) % 10u)));
    }
}

/* Freeze the falling piece, then pull every full row down. */
static void land(void) {
    uint16_t m = mask_of(piece, spin);
    for (int i = 0; i < 16; i++) {
        if ((m & (uint16_t)(1u << i)) == 0u) continue;
        int x = piece_x + (i & 3), y = piece_y + (i >> 2);
        if (y >= 0 && y < WELL_H) rows[y] = (uint16_t)(rows[y] | (1u << x));
    }
    score += 10u;
    for (int y = WELL_H - 1; y >= 0; y--) {
        if (rows[y] != FULL_ROW) continue;
        for (int k = y; k > 0; k--) rows[k] = rows[k - 1];
        rows[0] = 0;
        score += 100u;
        lines++;
        y++;                        /* the row that moved down needs the same test */
    }
}

/* Follow the 220 ms gravity tick, catching up at most eight steps. */
static void advance(uint32_t tick) {
    if (last_tick == NO_TICK || tick - last_tick > 8u) {
        seed_board(tick);
        piece = (uint8_t)(mix32(tick + 1u) % 7u);
        next_piece = (uint8_t)(mix32(tick + 2u) % 7u);
        spin = (uint8_t)(mix32(tick + 5u) % 4u);
        piece_x = 3, piece_y = 0;
        piece_prev_y = 0;
        spawn_tick = tick;
        last_tick = tick;
        return;
    }
    while (last_tick != tick) {
        last_tick++;
        if (fits(mask_of(piece, spin), piece_x, piece_y + 1)) {
            piece_prev_y = piece_y;
            piece_y++;
            continue;
        }
        land();
        piece = next_piece;
        next_piece = (uint8_t)(mix32(last_tick * 7u + 1u) % 7u);
        spin = (uint8_t)(mix32(last_tick + 11u) % 4u);
        piece_x = 3, piece_y = 0;
        piece_prev_y = 0;
        spawn_tick = last_tick;
        if (!fits(mask_of(piece, spin), piece_x, piece_y)) seed_board(last_tick);
    }
}

/* Up to four digits, no leading zeros, at most one zero. */
static void draw_num(kso_canvas_t *c, int x, int y, unsigned v) {
    char t[5];
    for (int i = 3; i >= 0; i--) { t[i] = (char)('0' + v % 10u); v /= 10u; }
    t[4] = '\0';
    int i = 0;
    while (i < 3 && t[i] == '0') i++;
    kso_draw_text(c, x, y, t + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    advance(s->now_ms / 200u);

    kso_rect(c, WELL_X - 1, WELL_Y - 1, WELL_W * CELL_W + 2, WELL_H * CELL_W + 2, true);
    for (int y = 0; y < WELL_H; y++)
        for (int x = 0; x < WELL_W; x++)
            if (((rows[y] >> x) & 1) != 0)
                kso_fill_rect(c, WELL_X + x * CELL_W + 1, WELL_Y + y * CELL_W + 1, 5, 5, true);

    /* the live piece fills its cell completely, so it reads against the stack;
       it accelerates into each row (ease_in = gravity), not a linear step */
    uint16_t m = mask_of(piece, spin);
    int fr = (int)((s->now_ms % 200u) * 256u / 200u);
    int yoff = piece_y > piece_prev_y ? CELL_W * ease_in(fr) / 256 - CELL_W : 0;
    for (int i = 0; i < 16; i++) {
        if ((m & (uint16_t)(1u << i)) == 0u) continue;
        int x = piece_x + (i & 3), y = piece_y + (i >> 2);
        if (x < 0 || x >= WELL_W || y < 0 || y >= WELL_H) continue;
        kso_fill_rect(c, WELL_X + x * CELL_W, WELL_Y + y * CELL_W + yoff, CELL_W, CELL_W, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    advance(s->now_ms / 200u);        /* both halves stay on the same tick */

    kso_draw_text(c, 2, 2, "NEXT", true);
    kso_rect(c, 17, 12, 30, 30, true);
    /* follow-through: preview fades in over 100 ms after each spawn (Bayer) */
    uint32_t age = (last_tick - spawn_tick) * 200u + (s->now_ms % 200u);
    int lvl = age < 100u ? ease_out((int)(age * 256u / 100u)) * 16 / 256 : 16;
    uint16_t m = mask_of(next_piece, 0);
    for (int i = 0; i < 16; i++) {
        if ((m & (uint16_t)(1u << i)) == 0u) continue;
        dither_fill(c, 19 + (i & 3) * 6, 14 + (i >> 2) * 6, 5, 5, lvl);
    }

    kso_draw_text(c, 2, 48, "SCORE", true);
    draw_num(c, 2, 58, (unsigned)score);
    kso_draw_text(c, 2, 70, "LEVEL", true);
    draw_num(c, 2, 80, 1u + (unsigned)lines / 4u);
    kso_draw_text(c, 2, 92, "LINES", true);
    draw_num(c, 2, 102, (unsigned)lines);
    kso_draw_text_centered(c, 32, 118, "TETRIS", true);

    /* gravity meter: how far the piece is through the 220 ms tick */
    int h = (int)((s->now_ms % 200u) * 52u / 200u);
    kso_rect(c, 52, 48, 8, 56, true);
    if (h > 0) kso_fill_rect(c, 54, 102 - h, 4, h, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
