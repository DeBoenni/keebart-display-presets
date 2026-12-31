// Animation: always
/*
 * PoC 15 — "Digital Rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Every column derives speed, phase and tail
 * length from its own hash, so the curtain never lines up; wpm shortens the
 * drop cadence. Nothing is randomised at run time: one now_ms plus one state
 * always paints the same frame.
 *
 * Left:  eight columns on an 8 px pitch and a 9 px cell pitch, each a head
 *        glyph plus a 5-7 cell tail that fades glyph -> block -> single pixel.
 * Right: a 16 column wall on a 4 px pitch with 3 px glyph slices, plus one hot
 *        column whose streak restarts from last_press_ms.
 */
#include "oled_canvas.h"

#define GLYPH_MS 100u            /* one cell per tick on the left half */
#define GLYPH_CELL 9             /* cell pitch: a 7 px glyph plus a 2 px gap */
#define GLYPH_ROWS 14u           /* 14 * 9 = 126 px of column */
#define WALL_MS 70u
#define WALL_CELL 7              /* the wall packs the glyphs with no gap */
#define WALL_ROWS 18u
#define WALL_COLS 16u
#define WALL_HOT 11u

/* Glyph pool; a cell never repeats itself because column and cell both feed in. */
static const char RAIN_GLYPHS[] = "0123456789ABCDEFGHJKLMNPQRSTUVWXYZ#$%&*+-<>";

/* Column, cell and tick together pick the character for one cell. */
static char rain_glyph(unsigned col, unsigned cell, uint32_t tick) {
    unsigned span = (unsigned)sizeof RAIN_GLYPHS - 1u;
    return RAIN_GLYPHS[(col * 7u + cell * 13u + tick * 5u) % span];
}

/* Trail cell on the left half: detail drops away as the cell ages. */
static void glyph_tail(kso_canvas_t *c, int x, int y, unsigned age, char ch) {
    if (age < 2u) {
        kso_draw_char(c, x, y, ch, true);
    } else if (age < 4u) {
        kso_fill_rect(c, x + 1, y + 2, 3, 3, true);
    } else {
        kso_px(c, x + 2, y + 3, true);
    }
}

/* One 8 px column of the left half: hash-defined speed, phase and tail. */
static void rain_column(kso_canvas_t *c, const kso_state_t *s, unsigned col) {
    unsigned h = (col * 53u + 17u) & 255u;
    unsigned speed = 1u + h % 3u + (unsigned)s->wpm / 55u;
    uint32_t tick = s->now_ms / GLYPH_MS;
    int head = (int)((tick * speed + h) % GLYPH_ROWS);
    unsigned trail = 4u + h % 3u;    /* 4..6 cells behind the head */
    int x = (int)col * 8;

    for (unsigned age = 0; age <= trail; age++) {
        int row = head - (int)age;
        if (row < 0) break;          /* the tail stops at the top edge */
        glyph_tail(c, x, row * GLYPH_CELL, age, rain_glyph(col, age, tick));
    }
}

/* 3 px slice of the 5x7 font: the only way 16 columns fit a 64 px half. */
static void glyph_slice(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int i = 0; i < 3; i++) {
        for (int row = 0; row < 7; row++) {
            if (cols[i] & (uint8_t)(1u << row)) kso_px(c, x + i, y + row, true);
        }
    }
}

/* Trail cell on the wall: full slice, then a bar, then one pixel. */
static void slice_tail(kso_canvas_t *c, int x, int y, unsigned age, char ch) {
    if (age < 2u) {
        glyph_slice(c, x, y, ch);
    } else if (age < 4u) {
        kso_fill_rect(c, x, y + 3, 3, 2, true);
    } else {
        kso_px(c, x + 1, y + 4, true);
    }
}

/* One wall column; the hot column is drawn separately. */
static void wall_column(kso_canvas_t *c, const kso_state_t *s, unsigned col) {
    unsigned h = (col * 37u + 91u) & 255u;
    unsigned speed = 1u + h % 2u + (unsigned)s->wpm / 70u;
    uint32_t tick = s->now_ms / WALL_MS;
    int head = (int)((tick * speed + h) % WALL_ROWS);
    unsigned trail = 3u + h % 2u;
    int x = (int)col * 4;

    for (unsigned age = 0; age <= trail; age++) {
        int row = head - (int)age;
        if (row < 0) break;
        slice_tail(c, x, row * WALL_CELL, age, rain_glyph(col + 8u, age + 6u, tick));
    }
}

/* Hot column: the streak is pinned to last_press_ms, so a key restarts it. */
static void wall_hot(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = s->now_ms - s->last_press_ms;   /* unsigned, wrap-safe */
    uint32_t tick = since / 45u;
    int head = (int)(tick % WALL_ROWS);
    int x = (int)WALL_HOT * 4;

    for (unsigned age = 0; age < 6u; age++) {
        int row = head - (int)age;
        if (row < 0) break;
        int y = row * WALL_CELL;
        glyph_slice(c, x, y, rain_glyph(WALL_HOT, age, tick));
        if (age < 2u) kso_vline(c, x + 3, y, 7, true);   /* twice-thick head */
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    for (unsigned col = 0; col < 8u; col++) rain_column(c, s, col);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    for (unsigned col = 0; col < WALL_COLS; col++) {
        if (col != WALL_HOT) wall_column(c, s, col);
    }
    wall_hot(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
