// Animation: events
/*
 * PoC — "Keymap Schematic" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven, purely reactive: every pixel is a pure function of the
 * live state, with no now_ms animation, so the firmware redraws only on
 * key presses and status changes.
 *
 * Both halves draw the schematic of THAT half of the split keyboard: a
 * 6x5 grid of 9x9 rounded key cells with 2 px gaps (spans the full 64 px
 * width) plus a 2-key thumb cluster dropped below on the inner edge. The
 * right half mirrors the columns and the thumb cluster.
 *
 * last_key is mapped to one of the 32 cells by a small FNV-1a string
 * hash, so the same key always lands in the same cell (mirrored on the
 * right); that cell is filled/inverted with the key's initial letter.
 * With no key yet nothing is highlighted and a dashed READY hint chip
 * shows instead.
 *
 * Left:  layer pill (filled number badge + layer_name) and four mod LED
 *        cells (C/S/A/G).
 * Right: small WPM line and L/R press counters.
 */
#include "oled_canvas.h"

#define KM_COLS    6
#define KM_ROWS    5
#define KM_CELLS   (KM_COLS * KM_ROWS)
#define KM_SLOTS   (KM_CELLS + 2)   /* grid + two thumb keys */
#define KM_CELL    9
#define KM_PITCH   (KM_CELL + 2)    /* 9 px cell + 2 px gap */
#define KM_GRID_Y  30
#define KM_THUMB_Y 87              /* thumb cluster dropped 4 px below grid */

/* FNV-1a over the key name: one fixed cell per key, both halves agree. */
static uint32_t key_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (const char *p = s; *p != '\0'; p++) {
        h ^= (uint32_t)(unsigned char)*p;
        h *= 16777619u;
    }
    return h;
}

/* Initial letter of the key name, uppercased; '?' if none printable. */
static char key_letter(const kso_state_t *s) {
    for (const char *p = s->last_key; *p != '\0'; p++) {
        unsigned char u = (unsigned char)*p;
        if (u > 32u && u <= 126u) {
            if (u >= (unsigned char)'a' && u <= (unsigned char)'z') {
                u = (unsigned char)(u - (unsigned char)'a' + (unsigned char)'A');
            }
            return (char)u;
        }
    }
    return '?';
}

/* Decimal digits of v, capped at `cap`; returns digit count. */
static int fmt_u32(char *out, uint32_t v, uint32_t cap) {
    if (v > cap) v = cap;
    char tmp[10];
    int n = 0;
    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u && n < 10);
    int m = 0;
    while (n > 0) out[m++] = tmp[--n];
    out[m] = '\0';
    return m;
}

/* Center t inside [x0, x0+w), truncating on the right if too wide. */
static void draw_center_fit(kso_canvas_t *c, int x0, int w, int y, const char *t, bool on) {
    int n = 0;
    while (t[n] != '\0' && (n + 1) * 6 - 1 <= w - 2) n++;
    int tw = n > 0 ? n * 6 - 1 : 0;
    for (int i = 0; i < n; i++) {
        kso_draw_char(c, x0 + (w - tw) / 2 + i * 6, y, t[i], on);
    }
}

/* Dashed rectangle: idle "no signal yet" styling for the READY hint. */
static void dashed_rect(kso_canvas_t *c, int x, int y, int w, int h) {
    for (int i = 0; i < w; i += 4) kso_hline(c, x + i, y, (w - i >= 3) ? 3 : (w - i), true);
    for (int i = 0; i < w; i += 4) kso_hline(c, x + i, y + h - 1, (w - i >= 3) ? 3 : (w - i), true);
    for (int j = 0; j < h; j += 4) kso_vline(c, x, y + j, (h - j >= 3) ? 3 : (h - j), true);
    for (int j = 0; j < h; j += 4) kso_vline(c, x + w - 1, y + j, (h - j >= 3) ? 3 : (h - j), true);
}

/* Top-left corner of schematic slot i (0..29 grid, 30/31 thumb keys). */
static void cell_pos(bool is_left, int i, int *x, int *y) {
    int col;
    if (i < KM_CELLS) {
        col = i % KM_COLS;
        *y = KM_GRID_Y + (i / KM_COLS) * KM_PITCH;
    } else {
        col = (i == KM_CELLS) ? (KM_COLS - 2) : (KM_COLS - 1);
        *y = KM_THUMB_Y;
    }
    if (!is_left) col = KM_COLS - 1 - col;   /* mirrored half */
    *x = col * KM_PITCH;
}

/* One 9x9 LED cell: filled with an inverted label when active. */
static void led_cell(kso_canvas_t *c, int x, int y, bool active, char label) {
    if (active) {
        kso_fill_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        kso_draw_char(c, x + 2, y + 1, label, false);
    } else {
        kso_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        kso_draw_char(c, x + 2, y + 1, label, true);
    }
}

/* The half-schematic: every cell outlined, the active one filled. */
static void draw_schematic(kso_canvas_t *c, const kso_state_t *s) {
    bool has_key = s->last_key[0] != '\0';
    int hi = has_key ? (int)(key_hash(s->last_key) % (uint32_t)KM_SLOTS) : -1;
    char letter = key_letter(s);
    for (int i = 0; i < KM_SLOTS; i++) {
        int x, y;
        cell_pos(s->is_left, i, &x, &y);
        if (i == hi) {
            kso_fill_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
            kso_draw_char(c, x + 2, y + 1, letter, false);
        } else {
            kso_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        }
    }
}

/* Bottom chip: full key name, or a dashed READY hint while idle. */
static void draw_status_chip(kso_canvas_t *c, const kso_state_t *s) {
    if (s->last_key[0] != '\0') {
        kso_round_rect(c, 1, 103, 62, 19, 3, true);
        draw_center_fit(c, 2, 60, 109, s->last_key, true);
    } else {
        dashed_rect(c, 1, 103, 62, 19);
        draw_center_fit(c, 2, 60, 109, "READY", true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Layer pill: filled number badge + name */
    kso_round_rect(c, 1, 1, 62, 13, 4, true);
    kso_fill_round_rect(c, 3, 3, 13, 9, 3, true);
    char ln[4];
    fmt_u32(ln, s->layer, 99u);
    draw_center_fit(c, 3, 13, 4, ln, false);
    const char *lname = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    draw_center_fit(c, 16, 46, 4, lname, true);

    /* Modifier LEDs, one cell per modifier */
    led_cell(c, 5, 17, (s->mods & KSO_MOD_CTRL) != 0, 'C');
    led_cell(c, 20, 17, (s->mods & KSO_MOD_SHIFT) != 0, 'S');
    led_cell(c, 35, 17, (s->mods & KSO_MOD_ALT) != 0, 'A');
    led_cell(c, 50, 17, (s->mods & KSO_MOD_GUI) != 0, 'G');

    draw_schematic(c, s);
    draw_status_chip(c, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Small WPM line */
    char wbuf[9];
    int n = 0;
    wbuf[n++] = 'W';
    wbuf[n++] = 'P';
    wbuf[n++] = 'M';
    wbuf[n++] = ' ';
    n += fmt_u32(wbuf + n, s->wpm, 999u);
    wbuf[n] = '\0';
    draw_center_fit(c, 0, 64, 3, wbuf, true);

    /* L/R press counters anchored at the two edges */
    char lbuf[6], rbuf[6];
    lbuf[0] = 'L';
    rbuf[0] = 'R';
    fmt_u32(lbuf + 1, s->left_presses, 9999u);
    fmt_u32(rbuf + 1, s->right_presses, 9999u);
    kso_draw_text(c, 2, 13, lbuf, true);
    kso_draw_text(c, 61 - kso_text_width(rbuf), 13, rbuf, true);

    draw_schematic(c, s);
    draw_status_chip(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
