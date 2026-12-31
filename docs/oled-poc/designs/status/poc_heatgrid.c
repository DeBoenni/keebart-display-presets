// Animation: events
/*
 * PoC 30 — "Press Heat Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: the frame is a pure function of the state snapshot, so it
 * redraws only when a key or a counter changes. Every cell owns a fixed hash
 * byte and darkens as the session press total passes that value, which gives a
 * per-cell heat level with no per-cell storage.
 *
 * Left:  6x8 cell grid, four shade buckets from centre dot to solid.
 * Right: session total, shade legend, hottest cell, L/R split bar.
 */
#include "oled_canvas.h"

#define COLS 6
#define ROWS 8
#define CELL_W 9
#define CELL_H 12
#define CELL_DX 10
#define CELL_DY 14
#define GRID_X 2
#define GRID_Y 4

/* Fixed per-cell byte; its value decides when the cell heats up. */
static uint32_t cell_hash(int idx) {
    uint32_t n = (uint32_t)idx * 2654435761u + 0x9E3779B9u;
    n ^= n >> 15;                          /* mix so neighbouring cells decorrelate */
    n *= 2246822519u;
    n ^= n >> 13;
    return (n >> 8) & 0xFFu;
}

/* Shade bucket 0..3 for one cell at the current session press total. */
static int cell_bucket(int idx, uint32_t presses) {
    uint32_t h = cell_hash(idx);
    uint32_t span = presses * 5u;          /* one press lifts five hash points */
    if (span <= h * 3u) return 0;          /* untouched */
    if (span <= h * 6u) return 1;          /* outline */
    if (span <= h * 12u) return 2;         /* outline with a core block */
    return 3;                              /* solid */
}

static void draw_cell(kso_canvas_t *c, int idx, int bucket) {
    int x = GRID_X + (idx % COLS) * CELL_DX;
    int y = GRID_Y + (idx / COLS) * CELL_DY;
    if (bucket <= 0) {
        /* a lone centre dot keeps an untouched cell readable as a cell */
        kso_px(c, x + CELL_W / 2, y + CELL_H / 2, true);
        return;
    }
    if (bucket >= 3) {
        /* inset by one pixel so a fully hot grid still reads as separate cells */
        kso_fill_rect(c, x + 1, y + 1, CELL_W - 2, CELL_H - 2, true);
        return;
    }
    kso_rect(c, x, y, CELL_W, CELL_H, true);
    if (bucket == 2) kso_fill_rect(c, x + 3, y + 4, 3, 4, true);
}

/* Unsigned value as decimal text, NUL terminated, at most ten digits. */
static void fmt_u32(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    for (int i = 0; i < COLS * ROWS; i++) draw_cell(c, i, cell_bucket(i, presses));
    kso_draw_text_centered(c, 32, 117, "PRESS HEAT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const char *const SHADE[4] = { "EMPTY", "LIGHT", "MEDIUM", "DENSE" };
    uint32_t presses = s->left_presses + s->right_presses;
    int best = 0, best_idx = 0;
    for (int i = 0; i < COLS * ROWS; i++) {
        int b = cell_bucket(i, presses);
        if (b > best) { best = b; best_idx = i; }
    }

    kso_draw_text_centered(c, 32, 2, "HEAT GRID", true);
    kso_hline(c, 2, 11, 60, true);

    char num[12];
    fmt_u32(num, presses);
    kso_draw_text(c, 3, 15, "TOTAL", true);
    kso_draw_text(c, 61 - kso_text_width(num), 15, num, true);
    kso_hline(c, 2, 26, 60, true);

    /* legend, densest swatch first */
    kso_fill_rect(c, 4, 31, 9, 9, true);
    kso_draw_text(c, 18, 32, "DENSE", true);
    kso_rect(c, 4, 43, 9, 9, true);
    kso_fill_rect(c, 7, 46, 3, 3, true);
    kso_draw_text(c, 18, 44, "MEDIUM", true);
    kso_rect(c, 4, 55, 9, 9, true);
    kso_draw_text(c, 18, 56, "LIGHT", true);
    kso_hline(c, 2, 70, 60, true);

    char cell[8];
    cell[0] = 'R';
    cell[1] = (char)('1' + best_idx / COLS);
    cell[2] = 'C';
    cell[3] = (char)('1' + best_idx % COLS);
    cell[4] = '\0';
    kso_draw_text_centered(c, 32, 74, "HOTTEST", true);
    kso_draw_text_centered(c, 32, 86, cell, true);
    kso_draw_text_centered(c, 32, 96, SHADE[best], true);

    /* split bar: solid for the left half, dither for the right half */
    kso_draw_text_centered(c, 32, 108, "L/R SPLIT", true);
    int left_w = 0;
    if (presses != 0u) left_w = (int)(s->left_presses * 58u / presses);
    kso_rect(c, 2, 116, 60, 8, true);
    kso_fill_rect(c, 3, 117, left_w, 6, true);
    for (int x = 3 + left_w; x < 61; x += 2) kso_vline(c, x, 117, 6, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
