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
 *
 * Motion: the phase clock is quantized to 100 ms per step (200 ms when
 * calm, 100 ms while typing fast). Hero: the travelling crest. Support:
 * WPM readout and level bar (telemetry — exact, no overshoot). Texture:
 * the faint lattice, now a true Bayer dither density that rises with the
 * wave instead of a binary dot. The binary dot/outline/core thresholds
 * become dithered fades: trough cells glow with density proportional to
 * the wave, crest outlines fade in via Bayer as the wave climbs, and the
 * solid core follows through one 100 ms frame after the crest passes
 * (dithered afterglow). Spatial stagger: one phase step per column, two
 * per row (left) — the wave itself is the stagger.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define LEFT_COLS    6
#define LEFT_ROWS   10
#define RIGHT_COLS   4
#define RIGHT_ROWS   6
#define LEVEL_MID   30              /* sine bands that pick lattice vs outline */
#define LEVEL_HIGH  86

/* Flat-sided hexagon drawn as six segments; hw and hh are the half extents.
 * level 16 = solid; lower = Bayer-dithered fade-in. */
static void hex_outline(kso_canvas_t *c, int cx, int cy, int hw, int hh, int level) {
    int h2 = hh / 2;
    kmo_line_d(c, cx, cy - hh, cx + hw, cy - h2, level);
    kmo_line_d(c, cx + hw, cy - h2, cx + hw, cy + h2, level);
    kmo_line_d(c, cx + hw, cy + h2, cx, cy + hh, level);
    kmo_line_d(c, cx, cy + hh, cx - hw, cy + h2, level);
    kmo_line_d(c, cx - hw, cy + h2, cx - hw, cy - h2, level);
    kmo_line_d(c, cx - hw, cy - h2, cx, cy - hh, level);
}

/* Wave brightness 0..127 for a cell, from one sine sample per hexagon. */
static int wave_v(uint32_t phase) {
    return (kso_sin32(phase) + 127) / 2;
}

/* One cell: dithered lattice glow in the trough, Bayer fade-in outline on
 * the climb, solid core at the crest, dithered afterglow one frame after. */
static void hex_cell(kso_canvas_t *c, int cx, int cy, int hw, int hh, int v, int v_prev) {
    if (v <= LEVEL_MID) {
        kmo_dither_px(c, cx, cy, v * 16 / (LEVEL_MID + 1));
        return;
    }
    int level = (v - LEVEL_MID) * 16 / (128 - LEVEL_MID);
    hex_outline(c, cx, cy, hw, hh, level);
    if (v > LEVEL_HIGH) {
        kso_px(c, cx - 1, cy, true);
        kso_px(c, cx, cy, true);
        kso_px(c, cx + 1, cy, true);
    } else if (v_prev > LEVEL_HIGH) {
        /* Follow-through: the core settles one 100 ms frame after the crest. */
        int gl = v * 16 / 128;
        kmo_dither_px(c, cx - 1, cy, gl);
        kmo_dither_px(c, cx, cy, gl);
        kmo_dither_px(c, cx + 1, cy, gl);
    }
}

/* Typing shortens the frame clock: 200 ms per phase step when calm,
 * 100 ms while typing fast — both quantized to 100 ms. */
static uint32_t clock_of(const kso_state_t *s) {
    uint32_t div = (s->wpm > 60u) ? 100u : 200u;
    return s->now_ms / div;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t clock = clock_of(s);
    for (int row = 0; row < LEFT_ROWS; row++) {
        int cy = 7 + row * 11;
        int shift = (row & 1) ? 4 : 0;          /* odd rows step half a pitch */
        for (int col = 0; col < LEFT_COLS; col++) {
            int cx = 6 + col * 9 + shift;
            /* downhill to the right: one step per column, two per row */
            uint32_t phase = clock + (uint32_t)(col + row * 2);
            hex_cell(c, cx, cy, 3, 4, wave_v(phase), wave_v(phase - 1u));
        }
    }
    kso_hline(c, 6, 112, 52, true);
    kso_draw_text_centered(c, 32, 118, "HEX WAVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t clock = clock_of(s);
    for (int row = 0; row < RIGHT_ROWS; row++) {
        int cy = 12 + row * 16;
        int shift = (row & 1) ? 7 : 0;          /* half a 14 px pitch */
        for (int col = 0; col < RIGHT_COLS; col++) {
            int cx = 8 + col * 14 + shift;
            /* uphill to the left: the phase falls as the cell moves right */
            uint32_t phase = clock + (uint32_t)(210 - col * 5 - row * 4);
            hex_cell(c, cx, cy, 5, 6, wave_v(phase), wave_v(phase - 1u));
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
