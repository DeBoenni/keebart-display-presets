// Animation: balanced
/*
 * PoC 68 — "Mandelbrot" (OLED 64x128, Sofle Choc Pro).
 *
 * Escape-time Mandelbrot in integer fixed point (256 = 1.0), inspired by
 * TurtleAnimations fractals/mandelbrot_visualizer.py and core/fractal_engine.py
 * (mandelbrot()). A 64x64 window maps the top half of the canvas; the window
 * center drifts slightly and the band phase rotates with now_ms.
 * Left:  the full set, x in [-2.2, 0.8], y in [-1.25, 1.25], banded escape
 *         counts over a drifting window, with max-iter and phase readouts.
 * Right: a zoomed window on the period-2 bulb around c = -1.0, a band palette
 *         strip and the max-iter label.
 *
 * Motion: the drift and band clocks are quantized to 100 ms (one step per
 * frame); the drift itself is a continuous ambient loop and stays linear
 * per spec. Hero: the drifting set. Support: readouts, palette strip.
 * Texture: the escape bands — the hard binary band test becomes a
 * Bayer-dithered density gradient (8 bands, level 16 down to 2), so the
 * set reads as soft contours instead of robotic on/off stripes; the
 * palette strip uses the same gradient. Follow-through: the band phase
 * lags the drift by one 100 ms frame. Anticipation: every 8000 ms the
 * band phase dips one step back for 100 ms before catching up.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define FP 256
#define ESC2 (4 * FP * FP)   /* escape radius 2.0 squared, in fixed point */
#define MAXIT 24

/* Escape iteration count for c = (cr, ci) / FP; returns MAXIT for interior. */
static int esc_count(int cr, int ci) {
    int zr = 0, zi = 0;
    for (int i = 0; i < MAXIT; i++) {
        int nr = (zr * zr - zi * zi) / FP + cr;
        int ni = (2 * zr * zi) / FP + ci;
        zr = nr;
        zi = ni;
        if (zr * zr + zi * zi > ESC2) return i + 1;
    }
    return MAXIT;
}

/* Band phase: lags the drift by one 100 ms frame (follow-through), with a
 * one-step anticipation dip during the first 100 ms of each 8 s. */
static int band_phase(uint32_t now_ms) {
    uint32_t f = now_ms / 100u;
    int phase = (int)((f - 1u) & 7u);
    if (now_ms % 8000u < 100u) phase = (phase + 7) & 7;
    return phase;
}

/* Draw a 64x64 escape-time window at (0,0); (cx,cy) center, (dx,dy) per px.
 * Bands are Bayer-dithered density gradients, not binary stripes. */
static void draw_window(kso_canvas_t *c, int cx, int cy, int dx, int dy, int phase) {
    for (int py = 0; py < 64; py++) {
        int ci = cy + (py - 32) * dy;
        for (int px = 0; px < 64; px++) {
            int cr = cx + (px - 32) * dx;
            int it = esc_count(cr, ci);
            if (it < MAXIT) {
                int idx = (it + phase) & 7;
                kmo_dither_px(c, px, py, 16 - idx * 2);
            }
        }
    }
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int phase = band_phase(s->now_ms);
    int drift = (int)((s->now_ms / 100u) % 25u) - 12;   /* quantized drift */
    kso_rect(c, 0, 0, 64, 64, true);
    /* x in [-2.2, 0.8] (center -0.7), y in [-1.25, 1.25] */
    draw_window(c, -179 + drift, 0, 12, 10, phase);
    kso_hline(c, 2, 66, 60, true);
    kso_draw_text_centered(c, 32, 70, "MANDELBROT", true);
    kso_draw_text(c, 2, 82, "X[-2.2,.8]", true);
    kso_draw_text(c, 2, 92, "Y +-1.25", true);
    kso_draw_text(c, 2, 104, "MAXIT", true);
    draw_u32(c, 38, 104, MAXIT);
    kso_draw_text(c, 2, 116, "PH", true);
    draw_u32(c, 20, 116, (uint32_t)phase);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int phase = band_phase(s->now_ms);
    kso_rect(c, 0, 0, 64, 64, true);
    /* zoomed period-2 bulb window around c = -1.0, range 0.5 x 0.5 */
    draw_window(c, -256, 0, 2, 2, phase);
    kso_hline(c, 2, 66, 60, true);
    kso_draw_text_centered(c, 32, 70, "BULB ZOOM", true);
    kso_draw_text(c, 2, 82, "C -1.0,0", true);
    kso_draw_text(c, 2, 92, "MAXIT", true);
    draw_u32(c, 38, 92, MAXIT);
    /* band palette strip: 20 cells showing the phase-shifted band gradient */
    kso_draw_text(c, 2, 104, "PALETTE", true);
    for (int i = 0; i < 20; i++) {
        int idx = (i + phase) & 7;
        int level = 16 - idx * 2;
        kso_rect(c, 2 + i * 3, 114, 3, 8, true);
        for (int dy = 1; dy < 7; dy++)
            for (int dx = 1; dx < 2; dx++)
                kmo_plot(c, 2 + i * 3 + dx, 114 + dy, level);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
