// Animation: always
/*
 * PoC 308 — "Micromouse" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: eight by eight cells of seven pixels, one cell per 130 ms. The
 * walls are two const bit tables, one byte per row: nine horizontal edges fit a
 * byte, nine vertical edges do not, so the right border is drawn separately. The
 * mouse follows a const table of 38 corridor cells that closes on itself, so the
 * loop needs no solver and no stored path; the ten cells it just left fade from
 * blocks to dots to prove where it came from.
 *
 * Left:  walled maze, goal box, mouse dot, ten fading trail dots, step/pass footer.
 * Right: legend, visited count, pass bar, wpm digits with a bar, lap count.
 */
#include "oled_canvas.h"

#define CELL 7
#define MAZE_X 3
#define MAZE_Y 5
#define CELLS 38
#define STEP_MS 130u

/* Horizontal edges: bit (7 - x) of row r, the line above cell row r. */
static const uint8_t H_WALL[9] = { 0xFF, 0x63, 0xBE, 0x71, 0x71, 0x6F, 0x77, 0x9F, 0xFF };
/* Vertical edges: bit (7 - c) of row r. Column 8 is the panel border, drawn always. */
static const uint8_t V_WALL[8] = { 0x8B, 0xB4, 0xBA, 0xFF, 0xF5, 0xF7, 0xA7, 0xDF };
/* The corridor, written as x | y << 4, closing from the last cell back to the first. */
static const uint8_t PATH[CELLS] = {
    0x71, 0x61, 0x60, 0x50, 0x40, 0x30, 0x20, 0x21, 0x11, 0x10,
    0x00, 0x01, 0x02, 0x03, 0x13, 0x14, 0x04, 0x05, 0x15, 0x16,
    0x17, 0x27, 0x26, 0x36, 0x46, 0x45, 0x35, 0x25, 0x24, 0x34,
    0x44, 0x43, 0x53, 0x54, 0x64, 0x63, 0x62, 0x72
};
#define GOAL_INDEX 19

/* A 2x scaled font glyph, ten by fourteen pixels. */
static void glyph2x(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned)(unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
        }
    }
}

/* Two digit readout; a single digit keeps the blank seat so the layout holds. */
static void digits2(char *out, unsigned value) {
    if (value > 99u) value = 99u;
    out[0] = value >= 10u ? (char)('0' + value / 10u) : ' ';
    out[1] = (char)('0' + value % 10u);
    out[2] = 0;
}

/* Centre of a maze cell, one pixel in from its wall. */
static int cell_cx(int cx) { return MAZE_X + cx * CELL + 3; }
static int cell_cy(int cy) { return MAZE_Y + cy * CELL + 3; }

static void draw_maze(kso_canvas_t *c) {
    for (int r = 0; r <= 8; r++) {
        for (int x = 0; x < 8; x++) {
            if ((H_WALL[r] >> (7 - x)) & 1u) {
                kso_hline(c, MAZE_X + x * CELL, MAZE_Y + r * CELL, CELL + 1, true);
            }
        }
    }
    for (int r = 0; r < 8; r++) {
        for (int cx = 0; cx < 8; cx++) {
            if ((V_WALL[r] >> (7 - cx)) & 1u) {
                kso_vline(c, MAZE_X + cx * CELL, MAZE_Y + r * CELL, CELL + 1, true);
            }
        }
    }
    kso_vline(c, MAZE_X + 8 * CELL, MAZE_Y, 8 * CELL + 1, true);   /* the ninth edge */
}

static void draw_goal(kso_canvas_t *c) {
    uint8_t goal = PATH[GOAL_INDEX];
    int gx = MAZE_X + (int)(goal & 15u) * CELL + 1;
    int gy = MAZE_Y + (int)(goal >> 4) * CELL + 1;
    kso_rect(c, gx, gy, 6, 6, true);
    kso_fill_rect(c, gx + 2, gy + 2, 2, 2, true);
}

/* The ten cells behind the mouse: blocks while fresh, single dots once old. */
static void draw_trail(kso_canvas_t *c, int index) {
    for (int k = 10; k >= 1; k--) {
        int i = index - k;
        if (i < 0) i += CELLS;
        uint8_t cell = PATH[i];
        int cx = cell_cx((int)(cell & 15u));
        int cy = cell_cy((int)(cell >> 4));
        if (k <= 3) kso_fill_rect(c, cx - 1, cy - 1, 2, 2, true);
        else if (k <= 7) kso_px(c, cx, cy, true);
        else kso_px(c, cx + (k & 1), cy, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t reached = s->now_ms / STEP_MS;
    int index = (int)(reached % (uint32_t)CELLS);
    char num[4];

    draw_maze(c);
    draw_goal(c);
    draw_trail(c, index);

    uint8_t head = PATH[index];
    int mx = cell_cx((int)(head & 15u));
    int my = cell_cy((int)(head >> 4));
    kso_fill_circle(c, mx, my, 1, true);

    for (int x = 3; x < 61; x += 3) kso_px(c, x, 66, true);        /* separator */
    kso_draw_text(c, 4, 72, "STEP", true);
    digits2(num, (unsigned)index + 1u);
    glyph2x(c, 4, 80, num[0]);
    glyph2x(c, 14, 80, num[1]);
    kso_draw_text(c, 36, 72, "CELL", true);
    num[0] = (char)('0' + (head & 15u));
    num[1] = ',';
    num[2] = (char)('0' + (head >> 4));
    num[3] = 0;
    kso_draw_text(c, 36, 84, num, true);

    kso_draw_text(c, 4, 100, "PASS", true);
    kso_rect(c, 4, 112, 56, 7, true);
    kso_fill_rect(c, 5, 113, (54 * (index + 1)) / CELLS, 5, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t reached = s->now_ms / STEP_MS;
    int index = (int)(reached % (uint32_t)CELLS);
    uint32_t lap = reached / (uint32_t)CELLS;
    char num[3];

    kso_fill_round_rect(c, 0, 2, (int)KSO_WIDTH, 11, 3, true);
    kso_draw_text(c, 2, 4, "MICROMOUSE", false);

    kso_fill_circle(c, 7, 23, 2, true);                            /* legend: mouse */
    kso_draw_text(c, 14, 20, "MOUSE", true);
    kso_rect(c, 4, 31, 7, 7, true);                                /* legend: goal */
    kso_fill_rect(c, 7, 34, 1, 1, true);
    kso_draw_text(c, 14, 32, "GOAL", true);
    kso_hline(c, 4, 47, 7, true);                                  /* legend: wall */
    kso_vline(c, 7, 44, 7, true);
    kso_draw_text(c, 14, 44, "WALL", true);

    kso_draw_text(c, 2, 58, "VISITED", true);
    digits2(num, (unsigned)CELLS);
    glyph2x(c, 2, 66, num[0]);
    glyph2x(c, 12, 66, num[1]);
    kso_rect(c, 28, 64, 34, 10, true);                             /* pass progress */
    kso_fill_rect(c, 29, 65, (32 * (index + 1)) / CELLS, 8, true);

    kso_draw_text(c, 2, 88, "WPM", true);
    digits2(num, (unsigned)s->wpm);
    glyph2x(c, 2, 96, num[0]);
    glyph2x(c, 12, 96, num[1]);
    kso_rect(c, 28, 98, 32, 10, true);
    int fill = (int)s->wpm * 28 / 130;
    if (fill > 28) fill = 28;
    kso_fill_rect(c, 29, 107 - fill, 30, fill, true);

    kso_draw_text(c, 2, 115, "LAP", true);
    digits2(num, (unsigned)(lap % 100u));
    kso_draw_text(c, 26, 115, num, true);
    for (int i = 0; i < 5; i++) kso_fill_rect(c, 44 + i * 4, 116, 3, 3, (int)(lap % 5u) > i);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
