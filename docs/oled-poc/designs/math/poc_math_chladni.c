// Animation: always
/*
 * PoC 920 - "Chladni Plate" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: nodal lines of a square vibrating plate, integer-only.
 * u(x,y) = cos(n*pi*x/L)*cos(m*pi*y/L) + cos(m*pi*x/L)*cos(n*pi*y/L),
 * every cosine read from kso_sin32(phase + 8) (32 steps per turn, so
 * pi = 16 steps and cos(p) = sin(p + 8)); a pixel is lit where |u| falls
 * below a breathing threshold, which is what draws the nodal lines.
 * The mode pair (n,m) walks (1,2),(2,3),(1,5),(3,4) every 4 s, a slow
 * phase drift slides the pattern sideways, and WPM widens the lines.
 * Every frame is a pure function of (state, now_ms).
 *
 * Left:  square plate frame with the lit nodal pattern inside, the
 *        active (n,m) label, four mode pips and a WPM readout.
 * Right: the 1-D slice of u along the plate's horizontal center row,
 *        drawn as a waveform on its zero baseline with nodal ticks,
 *        a traveling cursor and a "(n,m)=.." readout.
 */
#include "oled_canvas.h"

#define PL_X    2
#define PL_Y    10
#define PL_W    60
#define PL_H    60
#define IN_W    (PL_W - 2)          /* inner field: 58 px */
#define IN_H    (PL_H - 2)
#define L       IN_W                /* plate side in pixels */
#define Y0      (IN_H / 2)          /* center row of the field */
#define MODE_MS 4000u               /* dwell per (n,m) pair */
#define DRIFT_MS 320u               /* ms per phase step of the slide */
#define WAVE_MS 40u                 /* threshold wave clock divisor */
#define BASE_T  2600                /* base nodal threshold */
#define AMP     700                 /* threshold breathing amplitude */
#define PLOT_CY 64                  /* waveform zero baseline */
#define PLOT_AMP 46                 /* waveform half-height in px */

static const uint8_t MODES[4][2] = { {1,2}, {2,3}, {1,5}, {3,4} };

/* cos(k*pi*p/L) with an optional time drift on the argument; pi = 16 steps. */
static int cos_plate(int k, int p, uint32_t drift) {
    return kso_sin32(((uint32_t)k * 16u * (uint32_t)p) / (uint32_t)L + drift + 8u);
}

/* Chladni u at field coordinate (x,y); drift slides the pattern in x. */
static int plate_u(int n, int m, int x, int y, uint32_t drift) {
    int cnx = cos_plate(n, x, drift);
    int cmx = cos_plate(m, x, drift);
    int cny = cos_plate(n, y, 0u);
    int cmy = cos_plate(m, y, 0u);
    return cnx * cmy + cmx * cny;      /* |u| <= 2*127*127 = 32258 */
}

/* Breathing nodal threshold: base plus a diagonal wave over the field. */
static int thresh_at(int base, uint32_t t, int diag) {
    return base + (kso_sin32(t / WAVE_MS + (uint32_t)(diag * 2)) * AMP) / 127;
}

static void mode_str(char *out, int n, int m) {
    out[0] = '(';
    out[1] = (char)('0' + n);
    out[2] = ',';
    out[3] = (char)('0' + m);
    out[4] = ')';
    out[5] = '\0';
}

/* Zero-padded three-digit readout (WPM fits in a byte). */
static void draw_u8(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[4];
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int mi = (int)((t / MODE_MS) % 4u);
    int n = MODES[mi][0], m = MODES[mi][1];
    uint32_t drift = t / DRIFT_MS;
    int base = BASE_T + (int)s->wpm * 8;    /* typing widens the lines */

    kso_draw_text_centered(c, 32, 2, "CHLADNI", true);
    kso_rect(c, PL_X, PL_Y, PL_W, PL_H, true);

    for (int y = 0; y < IN_H; y++) {
        for (int x = 0; x < IN_W; x++) {
            int u = plate_u(n, m, x, y, drift);
            int au = u < 0 ? -u : u;
            if (au < thresh_at(base, t, x + y)) {
                kso_px(c, PL_X + 1 + x, PL_Y + 1 + y, true);
            }
        }
    }

    char mb[6];
    mode_str(mb, n, m);
    kso_draw_text_centered(c, 32, 74, mb, true);
    for (int i = 0; i < 4; i++) {
        int px = 16 + i * 9;
        if (i == mi) kso_fill_rect(c, px, 86, 5, 5, true);
        else kso_rect(c, px, 86, 5, 5, true);
    }
    kso_draw_text_centered(c, 32, 98, "MODE", true);
    kso_draw_text(c, 4, 114, "WPM", true);
    draw_u8(c, 28, 114, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int mi = (int)((t / MODE_MS) % 4u);
    int n = MODES[mi][0], m = MODES[mi][1];
    uint32_t drift = t / DRIFT_MS;
    int base = BASE_T + (int)s->wpm * 8;

    /* center-row cosines: the slice is exactly the left plate's mid row */
    int cyn = cos_plate(n, Y0, 0u);
    int cym = cos_plate(m, Y0, 0u);

    kso_draw_text_centered(c, 32, 2, "SLICE", true);
    kso_rect(c, 1, 14, 62, 100, true);           /* plot frame */
    kso_hline(c, 2, PLOT_CY, 60, true);          /* zero baseline */

    int prev_y = PLOT_CY;
    for (int i = 0; i < IN_W; i++) {
        int cnx = cos_plate(n, i, drift);
        int cmx = cos_plate(m, i, drift);
        int u = cnx * cym + cmx * cyn;
        int x = PL_X + 1 + i;
        int y = PLOT_CY - (u * PLOT_AMP) / 32258;
        if (i > 0) kso_line(c, x - 1, prev_y, x, y, true);
        else kso_px(c, x, y, true);
        int au = u < 0 ? -u : u;
        if (au < thresh_at(base, t, i)) kso_vline(c, x, 107, 4, true);
        prev_y = y;
    }

    /* traveling scan cursor across the plot */
    int cx = PL_X + 1 + (int)((t / 60u) % (uint32_t)IN_W);
    for (int y = 16; y < 112; y += 4) kso_px(c, cx, y, true);

    char mb[6];
    mode_str(mb, n, m);
    kso_draw_text(c, 1, 118, "(n,m)=", true);
    kso_draw_text(c, 35, 118, mb, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
