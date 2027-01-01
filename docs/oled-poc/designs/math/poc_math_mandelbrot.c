// Animation: always
/*
 * PoC 903 - "Mandelbrot" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Every frame is a pure function of
 * (state, now_ms), so the harness can diff frames. Both halves are
 * escape-time fractals in integer fixed point, rendered at half
 * resolution (32x48 cells) and upscaled 2x into a 64x96 field, with
 * the escape count mapped through a 4x4 Bayer ordered dither to 1 bit.
 *
 * Left:  Mandelbrot set. Fixed point starts at scale 256 (8 fractional
 *        bits); each zoom level adds one more fractional bit (capped at
 *        14, so z*z stays inside int32). The zoom center drifts on a slow
 *        Lissajous path around the seahorse valley while magnification
 *        sweeps 1x..4096x over a 12 s cycle, then wraps. Readouts:
 *        "x<mag>", "IT 14" and the zoom center "C".
 * Right: Julia set for c on the main cardioid, c = e^{it}/2 - e^{2it}/4
 *        with t taken from now_ms via kso_sin32 (one lap per 16 s) and
 *        fewer iterations (10), plus "x<mag>", "IT 14" and the "c"
 *        coordinate readouts.
 *
 * Every division is by a compile-time nonzero constant (127, 256, the
 * iteration caps, the zoom cycle), never by a state-derived value.
 *
 * Motion: this design already used Bayer ordered dithering, so the upgrade
 *   is deliberately minimal (restraint). The zoom progression is eased —
 *   magnification advances with ease-in-out over the 12 s cycle (dwells at
 *   1x and 4096x, sweeps through the middle) instead of linear steps, and
 *   the wrap is a 200 ms Bayer fade-out (ease-in) into a 200 ms fade-in
 *   (ease-out) instead of a hard cut. ANTICIPATION: the progress bar
 *   retracts 1 px during the last 100 ms of the cycle. FOLLOW-THROUGH:
 *   the readouts lag 100 ms behind the zoom and re-reveal staggered 100 ms
 *   apart at the cycle start (mag/IT row at +200 ms, center row at +300 ms).
 *   TEXTURE: the Julia c-ring breathes through the existing Bayer matrix
 *   on a 6.4 s loop; the zoom-center Lissajous drift (arcs by construction)
 *   runs one turn per 3200 ms. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define FIELD_W     64
#define FIELD_H     96
#define FIELD_TOP   12
#define CELL_STEP   20          /* cell pitch in coordinate units at 1x */
#define JULIA_STEP  26          /* Julia cell pitch in Q8 units */
#define MAXIT_M     14
#define MAXIT_J     10
#define ZOOM_CYCLE  12000u      /* ms per 1x..4096x zoom sweep */
#define MAX_ZOOM    12          /* 1 << 12 == 4096x */
#define FADE_MS     200u        /* Bayer fade at the zoom wrap */

/* Standard 4x4 ordered-dither thresholds, row-major (poc_plasma.c idiom).
 * Reused by the motion kit below — this design already had Bayer fades. */
static const uint8_t BAYER4[4][4] = {
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
};

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing on top
 * of the existing Bayer matrix. px_fade only SETS pixels. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || (int)BAYER4[y & 3][x & 3] < level) kso_px(c, x, y, true);
}

/* Escape-time iteration in fixed point with `shift` fractional bits.
 * |z| > 2 is tested before squaring, so z*z <= 4*S*S fits int32 even
 * at the deepest zoom (shift 14). Returns the iteration count. */
static int escape_iter(int zr, int zi, int cr, int ci, int shift, int maxit) {
    int s = 1 << shift;
    int two = 2 * s;
    int i = 0;
    while (i < maxit) {
        if (zr > two || zr < -two || zi > two || zi < -two) break;
        int zr2 = (zr * zr) >> shift;
        int zi2 = (zi * zi) >> shift;
        if (zr2 + zi2 > 4 * s) break;          /* |z|^2 > 4 escapes */
        int t = zr2 - zi2 + cr;
        zi = ((zr * zi) >> (shift - 1)) + ci;   /* 2*zr*zi/S + ci */
        zr = t;
        i++;
    }
    return i;
}

/* Map an escape count to a 4-bit shade 0..15; max iterations = white. */
static int shade(int iter, int maxit) {
    if (maxit <= 0) return 0;                   /* guard the division */
    int l = iter * 15 / maxit;
    if (l > 15) l = 15;
    if (l < 0) l = 0;
    return l;
}

/* Paint one 2x2-upscaled cell through the Bayer dither at output res. */
static void cell_px(kso_canvas_t *c, int hx, int hy, int level) {
    for (int dy = 0; dy < 2; dy++) {
        for (int dx = 0; dx < 2; dx++) {
            int x = 2 * hx + dx;
            int y = FIELD_TOP + 2 * hy + dy;
            kso_px(c, x, y, level > (int)BAYER4[y & 3][x & 3]);
        }
    }
}

/* Eased zoom level 0..12 at cycle phase (ease-in-out over the cycle). */
static int zoom_at(uint32_t phase) {
    int prog = (int)(phase * 256u / ZOOM_CYCLE);
    int z = (MAX_ZOOM * ease_in_out(prog)) / 256;
    if (z > MAX_ZOOM) z = MAX_ZOOM;
    return z;
}

/* Wrap fade: ease-out in over the first FADE_MS, ease-in out over the
 * last FADE_MS of the zoom cycle. */
static int fade_at(uint32_t phase) {
    if (phase < FADE_MS) {
        return (ease_out((int)(phase * 256u / FADE_MS)) * 16) / 256;
    }
    if (phase >= ZOOM_CYCLE - FADE_MS) {
        int prog = (int)((phase - (ZOOM_CYCLE - FADE_MS)) * 256u / FADE_MS);
        return 16 - (ease_in(prog) * 16) / 256;
    }
    return 16;
}

/* Write v as decimal into out; returns the digit count. */
static int dec(char *out, uint32_t v) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

/* Format a Q8 (scale 256) value as sign + '.' + two digits, "-.75". */
static void fmt_q8(char *out, int v) {
    int neg = v < 0;
    int a = neg ? -v : v;
    int d = a * 100 / 256;                      /* hundredths */
    if (d > 99) d = 99;
    out[0] = neg ? '-' : '+';
    out[1] = '.';
    out[2] = (char)('0' + d / 10);
    out[3] = (char)('0' + d % 10);
    out[4] = '\0';
}

/* Shared readout row: "x<mag>" at x and "IT <n>" at x2. */
static void readouts(kso_canvas_t *c, int z, int x, int x2, int maxit) {
    char buf[12];
    buf[0] = 'x';
    int n = dec(buf + 1, 1u << z);
    buf[1 + n] = '\0';
    kso_draw_text(c, x, 113, buf, true);

    char itb[8];
    itb[0] = 'I'; itb[1] = 'T'; itb[2] = ' ';
    n = dec(itb + 3, (uint32_t)maxit);
    itb[3 + n] = '\0';
    kso_draw_text(c, x2, 113, itb, true);
}

/* Julia c on the main cardioid: c = e^{it}/2 - e^{2it}/4, in Q8. */
static void julia_c(uint32_t th, int *cr, int *ci) {
    *cr = (kso_sin32(th + 8u) * 128 - kso_sin32(th * 2u + 8u) * 64) / 127;
    *ci = (kso_sin32(th) * 128 - kso_sin32(th * 2u) * 64) / 127;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % ZOOM_CYCLE;
    int z = zoom_at(phase);
    /* follow-through: readouts lag 100 ms behind the zoom */
    int z_lag = zoom_at(phase > 100u ? phase - 100u : 0u);
    int fade = fade_at(phase);

    /* Slow Lissajous drift of the zoom center around the seahorse valley
     * (arcs by construction; one turn per 3200 ms). */
    uint32_t a = s->now_ms / 100u;
    int cre8 = -191 + kso_sin32(a) * 4 / 127;
    int cim8 = 29 + kso_sin32(a + 8u) * 4 / 127;

    /* Coordinates keep 8+z fractional bits so the cell pitch stays CELL_STEP
       units at every zoom; the iteration scale is capped at 14 bits. */
    int drop = z > 6 ? z - 6 : 0;
    int iter_shift = 8 + z - drop;
    int cre = cre8 << z;
    int cim = cim8 << z;

    for (int hy = 0; hy < FIELD_H / 2; hy++) {
        int im = cim + (2 * hy + 1 - FIELD_H / 2) * CELL_STEP;
        for (int hx = 0; hx < FIELD_W / 2; hx++) {
            int re = cre + (2 * hx + 1 - FIELD_W / 2) * CELL_STEP;
            int iter = escape_iter(0, 0, re >> drop, im >> drop,
                                   iter_shift, MAXIT_M);
            cell_px(c, hx, hy, (shade(iter, MAXIT_M) * fade) / 16);
        }
    }

    kso_draw_text_centered(c, 32, 2, "MANDELBROT", true);

    /* zoom-cycle progress bar; anticipation: retracts 1 px during the
     * last 100 ms of the cycle, before the wrap */
    int fillw = 1 + (int)((phase * 58u) / ZOOM_CYCLE);
    if (phase >= ZOOM_CYCLE - 100u) fillw -= 1;
    if (fillw < 1) fillw = 1;
    kso_hline(c, 2, 11, 60, true);
    kso_fill_rect(c, 2, 10, fillw, 1, true);

    kso_hline(c, 2, 110, 60, true);
    /* follow-through + stagger: readout rows re-reveal 100 ms apart at the
     * cycle start (mag/IT at +200 ms, center row at +300 ms) */
    if (phase >= 200u) readouts(c, z_lag, 2, 35, MAXIT_M);
    if (phase >= 300u) {
        char cc[6];
        kso_draw_text(c, 2, 121, "C", true);
        fmt_q8(cc, cre8);
        kso_draw_text(c, 8, 121, cc, true);
        fmt_q8(cc, cim8);
        kso_draw_text(c, 32, 121, cc, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % ZOOM_CYCLE;
    int z_lag = zoom_at(phase > 100u ? phase - 100u : 0u);
    uint32_t th = s->now_ms / 500u;             /* one cardioid lap per 16 s */
    /* follow-through: the c readout lags 100 ms behind the riding dot */
    uint32_t th_lag = (s->now_ms - 100u) / 500u;

    int cr, ci, cr_lag, ci_lag;
    julia_c(th, &cr, &ci);
    julia_c(th_lag, &cr_lag, &ci_lag);

    for (int hy = 0; hy < FIELD_H / 2; hy++) {
        int zi0 = (2 * hy + 1 - FIELD_H / 2) * JULIA_STEP;
        for (int hx = 0; hx < FIELD_W / 2; hx++) {
            int zr0 = (2 * hx + 1 - FIELD_W / 2) * JULIA_STEP;
            int iter = escape_iter(zr0, zi0, cr, ci, 8, MAXIT_J);
            cell_px(c, hx, hy, shade(iter, MAXIT_J));
        }
    }

    kso_draw_text_centered(c, 32, 2, "JULIA", true);

    /* TEXTURE: c's angle ring breathing through the existing Bayer matrix;
     * the riding dot stays solid (HERO marker). */
    int rlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    for (int i = 0; i < 32; i++) {
        px_fade(c, 54 + kso_sin32((uint32_t)i) * 4 / 127,
                   6 - kso_sin32((uint32_t)i + 8u) * 4 / 127, rlevel);
    }
    kso_fill_circle(c, 54 + kso_sin32(th) * 4 / 127,
                       6 - kso_sin32(th + 8u) * 4 / 127, 1, true);

    kso_hline(c, 2, 110, 60, true);
    if (phase >= 200u) readouts(c, z_lag, 2, 35, MAXIT_M);
    if (phase >= 300u) {
        char cc[6];
        kso_draw_text(c, 2, 121, "c", true);
        fmt_q8(cc, cr_lag);
        kso_draw_text(c, 8, 121, cc, true);
        fmt_q8(cc, ci_lag);
        kso_draw_text(c, 32, 121, cc, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
