// Animation: balanced
/*
 * PoC 69 — "Julia" (OLED 64x128, Sofle Choc Pro).
 *
 * Julia-set escape time in integer fixed point (256 = 1.0), inspired by
 * TurtleAnimations fractals/julia_set_explorer.py and core/fractal_engine.py
 * (julia()). The seed c starts at -0.7 + 0.27015i and its phase slowly rotates
 * with now_ms, so the set morphs continuously.
 * Left:  the full Julia set in a 64x64 window, x in [-1.5, 1.45], y in
 *         [-1.25, 1.2], banded escape counts with rotating band phase.
 * Right: a zoomed tendril window plus the seed c printed as fixed-point
 *         digits and the max-iter label.
 *
 * Motion: the seed rotation and band clock are quantized to 100 ms (one
 * phase step per frame); the morph itself is a continuous ambient loop and
 * stays linear per spec. Hero: the morphing set. Support: seed digits,
 * readouts. Texture: the escape bands — the hard binary band test becomes
 * a Bayer-dithered density gradient (8 bands, level 16 down to 2), so the
 * set reads as soft contours instead of robotic on/off stripes.
 * Follow-through: the band phase lags the seed morph by one 100 ms frame.
 * Anticipation: every 8000 ms the band phase dips one step back for
 * 100 ms before catching up — a subtle wind-up before the next morph beat.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define FP 256
#define ESC2 (4 * FP * FP)   /* escape radius 2.0 squared, in fixed point */
#define MAXIT 24

/* Seed c = 0.75 * (cos a, sin a) with a = ~157.5 deg + slow rotation.
 * One phase step per 100 ms (quantized). */
static void seed_c(uint32_t now_ms, int *cr, int *ci) {
    uint32_t a = 14u + now_ms / 100u;      /* 14/32 circle ~ 157.5 deg */
    *cr = 192 * kso_sin32(a + 8u) / 127;   /* cos, radius 0.75 in fixed point */
    *ci = 192 * kso_sin32(a) / 127;         /* sin */
}

/* Band phase: lags the seed morph by one 100 ms frame (follow-through),
 * with a one-step anticipation dip during the first 100 ms of each 8 s. */
static int band_phase(uint32_t now_ms) {
    uint32_t f = now_ms / 100u;
    int phase = (int)((f - 1u) & 7u);
    if (now_ms % 8000u < 100u) phase = (phase + 7) & 7;
    return phase;
}

/* Escape iteration count for z0 = (zr, zi) / FP with constant c. */
static int julia_count(int zr, int zi, int cr, int ci) {
    for (int i = 0; i < MAXIT; i++) {
        int nr = (zr * zr - zi * zi) / FP + cr;
        int ni = (2 * zr * zi) / FP + ci;
        zr = nr;
        zi = ni;
        if (zr * zr + zi * zi > ESC2) return i + 1;
    }
    return MAXIT;
}

/* Draw a 64x64 escape-time window at (0,0); (cx,cy) center, (dx,dy) per px.
 * Bands are Bayer-dithered density gradients, not binary stripes. */
static void draw_window(kso_canvas_t *c, int cx, int cy, int dx, int dy,
                        int phase, int cr, int ci) {
    for (int py = 0; py < 64; py++) {
        int zi = cy + (py - 32) * dy;
        for (int px = 0; px < 64; px++) {
            int zr = cx + (px - 32) * dx;
            int it = julia_count(zr, zi, cr, ci);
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

/* Format a fixed-point value as "+0.29" / "-0.69" (buf >= 6 bytes). */
static void fmt_fixed(char *buf, int v) {
    int neg = v < 0;
    int a = neg ? -v : v;
    int ip = a / FP;
    int fp = (a % FP) * 100 / FP;
    if (ip > 9) ip = 9;
    buf[0] = neg ? '-' : '+';
    buf[1] = (char)('0' + ip);
    buf[2] = '.';
    buf[3] = (char)('0' + fp / 10);
    buf[4] = (char)('0' + fp % 10);
    buf[5] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cr, ci;
    seed_c(s->now_ms, &cr, &ci);
    int phase = band_phase(s->now_ms);
    kso_rect(c, 0, 0, 64, 64, true);
    /* x in [-1.5, 1.45], y in [-1.25, 1.2] */
    draw_window(c, 0, 0, 12, 10, phase, cr, ci);
    kso_hline(c, 2, 66, 60, true);
    kso_draw_text_centered(c, 32, 70, "JULIA SET", true);
    kso_draw_text(c, 2, 82, "X +-1.5", true);
    kso_draw_text(c, 2, 92, "Y +-1.25", true);
    kso_draw_text(c, 2, 104, "MAXIT", true);
    draw_u32(c, 38, 104, MAXIT);
    kso_draw_text(c, 2, 116, "PH", true);
    draw_u32(c, 20, 116, (uint32_t)phase);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cr, ci;
    seed_c(s->now_ms, &cr, &ci);
    int phase = band_phase(s->now_ms);
    char buf[8];
    kso_rect(c, 0, 0, 64, 64, true);
    /* zoomed tendril window, range 0.75 x 0.75 around (0.1, 0) */
    draw_window(c, 26, 0, 3, 3, phase, cr, ci);
    kso_hline(c, 2, 66, 60, true);
    kso_draw_text_centered(c, 32, 70, "TENDRILS", true);
    kso_draw_text(c, 2, 82, "CR", true);
    fmt_fixed(buf, cr);
    kso_draw_text(c, 20, 82, buf, true);
    kso_draw_text(c, 2, 92, "CI", true);
    fmt_fixed(buf, ci);
    kso_draw_text(c, 20, 92, buf, true);
    kso_draw_text(c, 2, 104, "MAXIT", true);
    draw_u32(c, 38, 104, MAXIT);
    kso_draw_text(c, 2, 116, "ZOOM 4X", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
