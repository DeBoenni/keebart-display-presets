// Animation: always
/*
 * PoC 40 — "Moire" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Two lattices whose pitches differ by one
 * pixel drift against each other; the beat between them is the wide band that
 * crosses the panel, and the whole frame is arithmetic on now_ms.
 *
 * Left:  a 4 px lattice against a 5 px lattice, drifting on both axes.
 * Right: a framed cell of stripes crossed with rings, and the WPM readout.
 *
 * Motion: all drift/sway clocks quantized to 100 ms (one step per frame).
 * Hero: the crest line sweeping the field (left) / the beat cell (right).
 * Support: the two lattices, readouts, pitch ruler. Texture: the lattices
 * themselves — slow ambient drift. The crest no longer sweeps linearly: it
 * eases across the field with ease-in-out over a 9000 ms cycle (slow at the
 * edges, quick through the middle) and drags a Bayer-dithered ghost of its
 * previous position one frame behind (follow-through). Restraint: the WPM /
 * STEP readouts are telemetry and keep exact values — no easing on data.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define FIELD_TOP    6
#define FIELD_BOT   99
#define STRIPE_PITCH 3
#define RING_STEP   96              /* squared-radius step between ring bands */
#define CREST_CYCLE 9000u           /* eased crest sweep, quantized */

/* Corner brackets frame the field and close it off above the labels. */
static void brackets(kso_canvas_t *c) {
    static const int8_t CORNER[4][2] = { {3,3}, {60,3}, {3,101}, {60,101} };
    for (int i = 0; i < 4; i++) {
        int arm_x = CORNER[i][0] > 32 ? CORNER[i][0] - 4 : CORNER[i][0];
        int arm_y = CORNER[i][1] > 32 ? CORNER[i][1] - 4 : CORNER[i][1];
        kso_hline(c, arm_x, CORNER[i][1], 5, true);
        kso_vline(c, CORNER[i][0], arm_y, 5, true);
    }
}

/* Dots on a fixed pitch, shifted by this lattice's own drift (quantized:
 * one pixel per 100/200/300 ms). */
static void lattice(kso_canvas_t *c, uint32_t clock, int pitch, uint32_t sx,
                    uint32_t sy, bool back) {
    int ox = (int)((clock / sx) % (uint32_t)pitch);
    int oy = (int)((clock / sy) % (uint32_t)pitch);
    if (back) {                     /* the second lattice slides the other way */
        ox = pitch - ox;
        oy = pitch - oy;
    }
    for (int y = FIELD_TOP + oy; y < FIELD_BOT; y += pitch) {
        for (int x = ox; x < (int)KSO_WIDTH; x += pitch) {
            kso_px(c, x, y, true);
        }
    }
}

/* The crest line sweeps the field once per 9000 ms cycle with ease-in-out
 * (slow at the edges, quick through the middle) and drags a Bayer-dithered
 * ghost of its position one 100 ms frame behind (follow-through). */
static void crest(kso_canvas_t *c, uint32_t now) {
    int span = FIELD_BOT - FIELD_TOP;
    int y = FIELD_TOP + kmo_ease_in_out_long(now % CREST_CYCLE, CREST_CYCLE) * span / 1000;
    int y_prev = FIELD_TOP
               + kmo_ease_in_out_long((now - 100u) % CREST_CYCLE, CREST_CYCLE) * span / 1000;
    for (int x = 1; x < (int)KSO_WIDTH; x += 3) {
        kso_px(c, x, y, true);
        kmo_dither_px(c, x, y_prev, 6);
    }
}

/* Comb of ticks at the two field pitches, so the legend states the ratio. */
static void pitch_ruler(kso_canvas_t *c, int y) {
    for (int i = 0; i < 6; i++) {
        kso_vline(c, 6 + i * 4, y, 3, true);     /* 4 px pitch */
        kso_vline(c, 34 + i * 5, y, 3, true);    /* 5 px pitch */
    }
}

/* Zero-padded three-digit counter, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* Stripes kept only on every third ring band, so gaps stay wide open.
 * Sway and band clocks quantized to 100/200 ms. */
static void stripe_cell(kso_canvas_t *c, uint32_t clock, int step, int cx, int cy) {
    int sway = (int)((clock / 100u) % (uint32_t)STRIPE_PITCH);
    int band0 = (int)((clock / 200u) % 3u);
    for (int y = 14; y < 100; y++) {
        int dy = y - cy;
        for (int x = 4; x < 60; x++) {
            int dx = x - cx;
            int band = (dx * dx + dy * dy) / step;
            if ((band + band0) % 3 != 0) continue;
            if ((x + sway) % STRIPE_PITCH != 0) continue;
            kso_px(c, x, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    brackets(c);
    lattice(c, s->now_ms, 4, 100u, 200u, false);
    lattice(c, s->now_ms, 5, 200u, 300u, true);
    crest(c, s->now_ms);
    kso_draw_text_centered(c, 32, 102, "MOIRE", true);
    pitch_ruler(c, 112);
    kso_draw_text_centered(c, 32, 118, "4 5 PX", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* faster typing packs the rings in, which sharpens the beat of the cell */
    int step = RING_STEP - (int)s->wpm / 3;
    if (step < 40) step = 40;

    kso_draw_text_centered(c, 32, 3, "BEAT", true);
    kso_round_rect(c, 2, 12, 60, 90, 4, true);
    stripe_cell(c, s->now_ms, step, 32, 56);

    char n[4], m[4];
    dec3(n, s->wpm);
    dec3(m, (uint32_t)step);
    kso_hline(c, 4, 105, 56, true);
    kso_draw_text(c, 4, 110, "WPM", true);
    kso_draw_text(c, 28, 110, n, true);
    kso_draw_text(c, 4, 118, "STEP", true);
    kso_draw_text(c, 34, 118, m, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
