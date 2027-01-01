// Animation: always
/*
 * PoC 901 - "Epicycles" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Fourier epicycles in the spirit of the
 * square-wave drawing: a chain of arms rotating head-to-tail, arm k with
 * amplitude ~1/(2k-1), and a pen at the chain tip that unrolls into a
 * horizontally scrolling wave band. Everything is integer math on the
 * 32-step sine table (amplitudes are scaled by 127, then divided), all
 * motion derives from now_ms, and the harmonic count N cycles 1..6.
 *
 * Left:  six-arm chain above a bottom band; the pen tip traces the
 *        square-wave approximation y = sum sin((2k-1)p)/(2k-1), scrolling
 *        with now_ms, N shown as pips.
 * Right: the same kind of chain below a top band tracing the
 *        triangle-wave approximation (alternating harmonic signs,
 *        amplitudes 1/(2k-1)^2), plus an "N=n" readout and the pen dot.
 *
 * Motion: the chain rotation keeps its linear loop (continuous ambient
 *   motion, one 1/32 turn per 100 ms frame), but every harmonic-count
 *   change is choreographed: ANTICIPATION — the whole chain contracts ~12%
 *   with ease-in during the last 100 ms of the N slot (counter-move before
 *   the new arm appears); FOLLOW-THROUGH — it settles back with ease-out
 *   during the first 100 ms, the newest arm's joint and the pen dot
 *   materialize through the Bayer matrix, and the N pips re-reveal
 *   staggered 100 ms apart (capped at 500 ms). The tip-to-pen connector
 *   bows through a 3 px sine arc instead of a straight line. TEXTURE: the
 *   band midline carries subliminal breathing Bayer dots. All beats
 *   quantized to 100 ms.
 */
#include "oled_canvas.h"

#define PHASE_DIV    100u   /* ms per 1/32 turn of the fundamental (1 frame) */
#define N_PERIOD_MS  1500u  /* ms each harmonic count N stays on screen     */
#define SIN_SCALE    127    /* fixed-point scale of kso_sin32                */
#define ACC_DIV      (SIN_SCALE * SIN_SCALE)

/* Left half: chain over a bottom band, pen at the band's right edge. */
#define L_PIV_X   32
#define L_PIV_Y   48
#define L_AMP0    17        /* first arm amplitude in px (1/(2k-1) chain)   */
#define L_BAND_Y0 86
#define L_BAND_H  40
#define L_PEN_X   61

/* Right half: band on top, chain below, pen at the band's left edge. */
#define R_PIV_X   32
#define R_PIV_Y   80
#define R_AMP0    18        /* first arm amplitude in px (triangle chain)  */
#define R_BAND_Y0 11
#define R_BAND_H  36
#define R_PEN_X   2

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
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

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Anticipation + follow-through around each harmonic-count change: the
 * chain contracts ~12% with ease-in during the last 100 ms of the N slot,
 * then settles back with ease-out during the first 100 ms of the next. */
static int chain_scale(uint32_t t) {
    uint32_t t_in = t % N_PERIOD_MS;
    if (t_in >= N_PERIOD_MS - 100u) {
        int prog = (int)((t_in - (N_PERIOD_MS - 100u)) * 256u / 100u);
        return 256 - (32 * ease_in(prog)) / 256;
    }
    if (t_in < 100u) {
        return 224 + (32 * ease_out((int)(t_in * 256u / 100u))) / 256;
    }
    return 256;
}

/* Arm k amplitude in 1/127 px fixed point: amp0*127/(2k-1), or
 * amp0*127/(2k-1)^2 for the triangle chain (alternating signs applied by
 * the caller), scaled by the anticipation/settle factor (256 = full). */
static int arm_amp_fp(int k, int amp0, bool tri, int scale) {
    int d = 2 * k - 1;
    int a = amp0 * SIN_SCALE;
    int v = tri ? a / (d * d) : a / d;
    return (v * scale) / 256;
}

/* Signed vertical offset (px) of the chain tip at phase ph:
 * sum over arms of (+/-) amp_k * sin((2k-1)*ph), accumulated in fixed
 * point and divided once so sub-pixel arms still add up. */
static int tip_offset(uint32_t ph, int n, int amp0, bool tri, int scale) {
    int acc = 0;
    for (int k = 1; k <= n; k++) {
        int s = kso_sin32((uint32_t)(2 * k - 1) * ph);
        if (tri && (k & 1) == 0) s = -s;      /* alternating harmonic signs */
        acc += arm_amp_fp(k, amp0, tri, scale) * s;
    }
    return acc / ACC_DIV;
}

/* Draw the epicycle chain for phase ph: a circle per arm at its joint, an
 * arm line joint-to-joint, and a dot on every joint. The newest arm
 * materializes through the Bayer matrix while new_fade < 16 (follow-through
 * after a harmonic-count change). Returns the tip. */
static void draw_chain(kso_canvas_t *c, uint32_t ph, int n, int amp0, bool tri,
                       int scale, int new_fade,
                       int piv_x, int piv_y, int *tx, int *ty) {
    int jx = 0, jy = 0;                 /* joint offset, 1/ACC_DIV px units */
    int cx = piv_x, cy = piv_y;
    kso_fill_circle(c, piv_x, piv_y, 1, true);
    for (int k = 1; k <= n; k++) {
        bool newest = (k == n) && (new_fade < 16);
        int a = arm_amp_fp(k, amp0, tri, scale);
        int r = a / SIN_SCALE;          /* circle radius in whole px */
        if (r >= 1) {
            if (newest) {
                for (int s = 0; s < 32; s++) {
                    int px = cx + (r * kso_sin32((uint32_t)s + 8u)) / SIN_SCALE;
                    int py = cy - (r * kso_sin32((uint32_t)s)) / SIN_SCALE;
                    px_fade(c, px, py, new_fade);
                }
            } else {
                int lx = cx + r, ly = cy;   /* s = 0 point closes the 32-gon */
                for (int s = 1; s <= 32; s++) {
                    int px = cx + (r * kso_sin32((uint32_t)s + 8u)) / SIN_SCALE;
                    int py = cy - (r * kso_sin32((uint32_t)s)) / SIN_SCALE;
                    kso_line(c, lx, ly, px, py, true);
                    lx = px; ly = py;
                }
            }
        }
        jx += a * kso_sin32((uint32_t)(2 * k - 1) * ph + 8u);   /* cos */
        jy += a * kso_sin32((uint32_t)(2 * k - 1) * ph);         /* sin */
        int nx = piv_x + jx / ACC_DIV;
        int ny = piv_y - jy / ACC_DIV;
        kso_line(c, cx, cy, nx, ny, true);
        if (newest) px_fade(c, nx, ny, new_fade);
        else kso_fill_circle(c, nx, ny, 1, true);
        cx = nx; cy = ny;
    }
    *tx = cx;
    *ty = cy;
}

/* Scrolling wave band in a framed strip: one pixel column per x, phase
 * advancing away from the pen column so the wave slides with now_ms.
 * TEXTURE: subliminal breathing Bayer dots on the midline. */
static void draw_band(kso_canvas_t *c, uint32_t ph, int n, int amp0, bool tri,
                      int scale, int y0, int h, int pen_x, bool pen_right) {
    int mid = y0 + h / 2;
    kso_rect(c, 1, y0, 62, h, true);
    for (int x = 2; x <= 61; x++) {
        int lvl = 4 + (kso_sin32(ph / 4u + (uint32_t)x / 8u) * 2) / 127; /* 2..6 */
        px_fade(c, x, mid, lvl);
    }
    for (int x = 2; x <= 61; x++) {
        int d = pen_right ? (pen_x - x) : (x - pen_x);
        uint32_t phx = ph + (uint32_t)d;
        int y = mid - tip_offset(phx, n, amp0, tri, scale);
        kso_px(c, x, y, true);
    }
}

/* Tip-to-pen connector bowing through a 3 px sine arc (no straight lines
 * for organic motion). */
static void draw_connector(kso_canvas_t *c, int tx, int ty, int pen_x, int pen_y,
                           uint32_t ph) {
    int mx = (tx + pen_x) / 2;
    int my = (ty + pen_y) / 2 + (kso_sin32(ph + 16u) * 3) / 127;
    kso_line(c, tx, ty, mx, my, true);
    kso_line(c, mx, my, pen_x, pen_y, true);
}

/* Pen dot: solid at rest, Bayer materialize during the first 100 ms of an
 * N slot (follow-through after the chain settles). */
static void draw_pen(kso_canvas_t *c, int x, int y, uint32_t t_in) {
    if (t_in < 100u) {
        px_fade(c, x, y, (ease_out((int)(t_in * 256u / 100u)) * 16) / 256);
    } else {
        kso_fill_circle(c, x, y, 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t ph = (s->now_ms / PHASE_DIV) & 31u;
    int n = 1 + (int)((s->now_ms / N_PERIOD_MS) % 6u);
    uint32_t t_in = s->now_ms % N_PERIOD_MS;
    int scale = chain_scale(s->now_ms);
    int new_fade = 16;
    if (t_in < 100u) new_fade = (ease_out((int)(t_in * 256u / 100u)) * 16) / 256;
    int tx, ty;

    kso_draw_text_centered(c, 32, 2, "SQUARE", true);
    draw_chain(c, ph, n, L_AMP0, false, scale, new_fade, L_PIV_X, L_PIV_Y, &tx, &ty);

    int pen_y = L_BAND_Y0 + L_BAND_H / 2 - tip_offset(ph, n, L_AMP0, false, scale);
    draw_connector(c, tx, ty, L_PEN_X, pen_y, ph);
    draw_band(c, ph, n, L_AMP0, false, scale, L_BAND_Y0, L_BAND_H, L_PEN_X, true);
    draw_pen(c, L_PEN_X, pen_y, t_in);

    /* N as pips, re-revealing staggered 100 ms apart (cap 500 ms) with a
     * Bayer fade-in on each pip's first frame */
    for (int i = 0; i < n; i++) {
        int st = i * 100;
        if (st > 500) st = 500;
        if (t_in < (uint32_t)st) continue;
        int lvl = 16;
        if (t_in - (uint32_t)st < 100u) {
            lvl = (ease_out((int)((t_in - (uint32_t)st) * 256u / 100u)) * 16) / 256;
        }
        for (int yy = 0; yy < 4; yy++) {
            for (int xx = 0; xx < 4; xx++) {
                px_fade(c, 3 + i * 6 + xx, 12 + yy, lvl);
            }
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t ph = (s->now_ms / PHASE_DIV) & 31u;
    int n = 1 + (int)((s->now_ms / N_PERIOD_MS) % 6u);
    uint32_t t_in = s->now_ms % N_PERIOD_MS;
    int scale = chain_scale(s->now_ms);
    int new_fade = 16;
    if (t_in < 100u) new_fade = (ease_out((int)(t_in * 256u / 100u)) * 16) / 256;
    int tx, ty;

    kso_draw_text_centered(c, 32, 2, "TRI", true);
    draw_band(c, ph, n, R_AMP0, true, scale, R_BAND_Y0, R_BAND_H, R_PEN_X, false);

    int pen_y = R_BAND_Y0 + R_BAND_H / 2 - tip_offset(ph, n, R_AMP0, true, scale);
    draw_chain(c, ph, n, R_AMP0, true, scale, new_fade, R_PIV_X, R_PIV_Y, &tx, &ty);
    draw_connector(c, tx, ty, R_PEN_X, pen_y, ph);
    draw_pen(c, R_PEN_X, pen_y, t_in);

    /* follow-through: the N readout lags one frame behind the chain */
    int n_shown = (t_in < 100u && n > 1) ? n - 1 : n;
    char buf[4] = { 'N', '=', (char)('0' + n_shown), '\0' };
    kso_draw_text(c, 2, 114, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
