// Animation: always
/*
 * PoC 41 — "Hex Wave" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A travelling sine lifts hexagon outlines out
 * of a faint lattice, so each frame is one phase number per cell on top of
 * now_ms and nothing is carried between frames.
 *
 * Left:  small hexagons, wave running down and to the right, staggered rows.
 * Right: large hexagons, wave running up and to the left, plus the WPM readout.
 */
#include "oled_canvas.h"

#define LEFT_COLS    6
#define LEFT_ROWS   10
#define RIGHT_COLS   4
#define RIGHT_ROWS   6
#define CLOCK_MIN   20u             /* floor for the per-frame clock divide */
#define LEVEL_MID   30              /* sine bands that pick outline vs dot */
#define LEVEL_HIGH  86

/* Flat-sided hexagon drawn as six segments; hw and hh are the half extents. */
static void hex_outline(kso_canvas_t *c, int cx, int cy, int hw, int hh) {
    int h2 = hh / 2;
    kso_line(c, cx, cy - hh, cx + hw, cy - h2, true);
    kso_line(c, cx + hw, cy - h2, cx + hw, cy + h2, true);
    kso_line(c, cx + hw, cy + h2, cx, cy + hh, true);
    kso_line(c, cx, cy + hh, cx - hw, cy + h2, true);
    kso_line(c, cx - hw, cy + h2, cx - hw, cy - h2, true);
    kso_line(c, cx - hw, cy - h2, cx, cy - hh, true);
}

/* 0 = trough, 1 = crest outline, 2 = crest with a solid core. */
static void hex_cell(kso_canvas_t *c, int cx, int cy, int hw, int hh, int level) {
    if (level < 1) {
        kso_px(c, cx, cy, true);
        return;
    }
    hex_outline(c, cx, cy, hw, hh);
    if (level > 1) {
        kso_px(c, cx - 1, cy, true);
        kso_px(c, cx, cy, true);
        kso_px(c, cx + 1, cy, true);
    }
}

/* Brightness 0..2 for a cell, from one sine sample per hexagon. */
static int wave_level(uint32_t phase) {
    int v = (kso_sin32(phase) + 127) / 2;       /* 0..127 */
    if (v > LEVEL_HIGH) return 2;
    if (v > LEVEL_MID) return 1;
    return 0;
}

/* Typing shortens the frame clock, so the swell travels faster while busy. */
static uint32_t clock_of(const kso_state_t *s, uint32_t base) {
    uint32_t div = base - (uint32_t)s->wpm / 8u;
    if (div < CLOCK_MIN) div = CLOCK_MIN;       /* clamped, never a zero divisor */
    return s->now_ms / div;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t clock = clock_of(s, 48u);
    for (int row = 0; row < LEFT_ROWS; row++) {
        int cy = 7 + row * 11;
        int shift = (row & 1) ? 4 : 0;          /* odd rows step half a pitch */
        for (int col = 0; col < LEFT_COLS; col++) {
            int cx = 6 + col * 9 + shift;
            /* downhill to the right: one step per column, two per row */
            uint32_t phase = clock + (uint32_t)(col + row * 2);
            hex_cell(c, cx, cy, 3, 4, wave_level(phase));
        }
    }
    kso_hline(c, 6, 112, 52, true);
    kso_draw_text_centered(c, 32, 118, "HEX WAVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t clock = clock_of(s, 60u);
    for (int row = 0; row < RIGHT_ROWS; row++) {
        int cy = 12 + row * 16;
        int shift = (row & 1) ? 7 : 0;          /* half a 14 px pitch */
        for (int col = 0; col < RIGHT_COLS; col++) {
            int cx = 8 + col * 14 + shift;
            /* uphill to the left: the phase falls as the cell moves right */
            uint32_t phase = clock + (uint32_t)(210 - col * 5 - row * 4);
            hex_cell(c, cx, cy, 5, 6, wave_level(phase));
        }
    }

    char n[4];
    n[0] = (char)('0' + (int)((s->wpm / 100u) % 10u));
    n[1] = (char)('0' + (int)((s->wpm / 10u) % 10u));
    n[2] = (char)('0' + (int)(s->wpm % 10u));
    n[3] = '\0';
    kso_hline(c, 4, 102, 56, true);
    kso_draw_text(c, 4, 108, "WPM", true);
    kso_draw_text(c, 28, 108, n, true);

    /* level bar fills to 200 wpm, so intensity reads at a glance */
    int w = (int)s->wpm * 54 / 200;
    if (w < 1) w = 1;
    kso_rect(c, 4, 117, 56, 5, true);
    kso_fill_rect(c, 5, 118, w, 3, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
