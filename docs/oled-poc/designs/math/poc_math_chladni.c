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
 *
 * Motion: mode changes are 300 ms Bayer-dithered crossfades (ease-in-out
 *   mix) instead of hard cuts — the HERO pattern dissolves into the next
 *   mode. Anticipation: during the last 100 ms of each slot the nodal
 *   threshold tightens with ease-in so the lines retract before the morph.
 * Follow-through: the (n,m) label and mode pips settle 400 ms in (one
 *   frame after the crossfade lands), the active pip filling staggered
 *   100 ms per pip through a Bayer fade. SUPPORT: the right-half scan
 *   cursor sweeps with ease-in-out over 2000 ms plus a 200 ms hold and a
 *   1 px sine bob (arc). TEXTURE: the plate frame breathes through the
 *   Bayer matrix on a 6.4 s loop; drift (300 ms/step) and threshold
 *   breathing (100 ms clock) stay ambient. All beats quantized to 100 ms.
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
#define XFADE_MS 300u               /* Bayer crossfade between mode pairs */
#define SETTLE_MS 400u              /* label/pips settle after the crossfade */
#define DRIFT_MS 300u               /* ms per phase step of the slide */
#define WAVE_MS 100u                /* threshold wave clock (100 ms quantum) */
#define BASE_T  2600                /* base nodal threshold */
#define AMP     700                 /* threshold breathing amplitude */
#define PLOT_CY 64                  /* waveform zero baseline */
#define PLOT_AMP 46                 /* waveform half-height in px */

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

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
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

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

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

/* Mode-slot bookkeeping shared by both halves: current/previous mode, the
 * ease-in-out crossfade mix (0..256) and the anticipation-tightened base. */
static void mode_state(uint32_t t, int *mi, int *prev_mi, int *mix, int *base, uint8_t wpm) {
    int t_in = (int)(t % MODE_MS);
    *mi = (int)((t / MODE_MS) % 4u);
    *prev_mi = (*mi + 3) % 4;
    *mix = 256;
    if (t_in < (int)XFADE_MS) *mix = ease_in_out((t_in * 256) / (int)XFADE_MS);
    *base = BASE_T + (int)wpm * 8;    /* typing widens the lines */
    /* anticipation: last 100 ms of the slot, threshold tightens (ease-in)
     * so the nodal lines retract before the morph */
    if (t_in >= (int)(MODE_MS - 100u)) {
        int antic = ease_in((t_in - (int)(MODE_MS - 100u)) * 256 / 100);
        *base = (*base * (1024 - antic * 128)) / 1024;
    }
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
    int mi, prev_mi, mix, base;
    mode_state(t, &mi, &prev_mi, &mix, &base, s->wpm);
    int n = MODES[mi][0], m = MODES[mi][1];
    int pn = MODES[prev_mi][0], pm = MODES[prev_mi][1];
    uint32_t drift = t / DRIFT_MS;
    int lvl_new = (mix * 16) / 256;
    int t_in = (int)(t % MODE_MS);

    kso_draw_text_centered(c, 32, 2, "CHLADNI", true);

    /* TEXTURE: plate frame breathing through the Bayer matrix (6.4 s loop) */
    int flevel = 12 + (kso_sin32(t / 200u) * 3) / 127;   /* 9..15 */
    for (int i = 0; i < PL_W; i++) {
        px_fade(c, PL_X + i, PL_Y, flevel);
        px_fade(c, PL_X + i, PL_Y + PL_H - 1, flevel);
    }
    for (int j = 0; j < PL_H; j++) {
        px_fade(c, PL_X, PL_Y + j, flevel);
        px_fade(c, PL_X + PL_W - 1, PL_Y + j, flevel);
    }

    /* HERO: nodal pattern; during the first 300 ms of a slot it
     * crossfades from the previous mode through the Bayer matrix */
    for (int y = 0; y < IN_H; y++) {
        for (int x = 0; x < IN_W; x++) {
            int u = plate_u(n, m, x, y, drift);
            int au = u < 0 ? -u : u;
            bool on_new = au < thresh_at(base, t, x + y);
            bool on = on_new;
            if (lvl_new < 16) {
                int uo = plate_u(pn, pm, x, y, drift);
                int auo = uo < 0 ? -uo : uo;
                bool on_old = auo < thresh_at(base, t, x + y);
                int th = (int)BAYER4[((y & 3) << 2) | (x & 3)];
                on = (on_new && th < lvl_new) || (on_old && th >= lvl_new);
            }
            if (on) kso_px(c, PL_X + 1 + x, PL_Y + 1 + y, true);
        }
    }

    /* follow-through: label shows the previous mode until the crossfade
     * has landed plus one frame (400 ms) */
    int mi_shown = (t_in < (int)SETTLE_MS) ? prev_mi : mi;
    char mb[6];
    mode_str(mb, MODES[mi_shown][0], MODES[mi_shown][1]);
    kso_draw_text_centered(c, 32, 74, mb, true);

    /* SUPPORT: mode pips; the active pip fills staggered 100 ms per pip
     * (300 ms span, under the 500 ms cap) with a Bayer fade-in */
    for (int i = 0; i < 4; i++) {
        int px = 16 + i * 9;
        int fill_t = (int)SETTLE_MS + i * 100;
        if (i == mi_shown && t_in >= fill_t) {
            int lvl = 16;
            if (t_in - fill_t < 100) {
                lvl = (ease_out((t_in - fill_t) * 256 / 100) * 16) / 256;
            }
            for (int yy = 0; yy < 5; yy++) {
                for (int xx = 0; xx < 5; xx++) {
                    px_fade(c, px + xx, 86 + yy, lvl);
                }
            }
        } else {
            kso_rect(c, px, 86, 5, 5, true);
        }
    }
    kso_draw_text_centered(c, 32, 98, "MODE", true);
    kso_draw_text(c, 4, 114, "WPM", true);
    draw_u8(c, 28, 114, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int mi, prev_mi, mix, base;
    mode_state(t, &mi, &prev_mi, &mix, &base, s->wpm);
    int n = MODES[mi][0], m = MODES[mi][1];
    int pn = MODES[prev_mi][0], pm = MODES[prev_mi][1];
    uint32_t drift = t / DRIFT_MS;
    int lvl_new = (mix * 16) / 256;
    int t_in = (int)(t % MODE_MS);

    /* center-row cosines: the slice is exactly the left plate's mid row */
    int cyn = cos_plate(n, Y0, 0u);
    int cym = cos_plate(m, Y0, 0u);
    int pcn = cos_plate(pn, Y0, 0u);
    int pcm = cos_plate(pm, Y0, 0u);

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
        int au = u < 0 ? -u : u;
        bool tick_new = au < thresh_at(base, t, i);
        if (lvl_new >= 16) {
            if (i > 0) kso_line(c, x - 1, prev_y, x, y, true);
            else kso_px(c, x, y, true);
            if (tick_new) kso_vline(c, x, 107, 4, true);
        } else {
            /* dithered crossfade: per column the Bayer matrix picks the
             * old or the new sample, so the waveform dissolves into the
             * next mode instead of cutting */
            int pcnx = cos_plate(pn, i, drift);
            int pcmx = cos_plate(pm, i, drift);
            int uo = pcnx * pcm + pcmx * pcn;
            int yo = PLOT_CY - (uo * PLOT_AMP) / 32258;
            int auo = uo < 0 ? -uo : uo;
            bool tick_old = auo < thresh_at(base, t, i);
            int th = (int)BAYER4[((i & 3) << 2) | (x & 3)];
            kso_px(c, x, (th < lvl_new) ? y : yo, true);
            if (th < lvl_new ? tick_new : tick_old) kso_vline(c, x, 107, 4, true);
        }
        prev_y = y;
    }

    /* SUPPORT: traveling scan cursor — ease-in-out sweep over 2000 ms,
     * 200 ms hold at the right edge (hold discipline), 1 px sine bob (arc) */
    uint32_t cyc2 = t % 2200u;
    int cprog = (cyc2 < 2000u) ? (int)(cyc2 * 256u / 2000u) : 256;
    int cx = PL_X + 1 + ((IN_W - 1) * ease_in_out(cprog)) / 256;
    int cbob = (cyc2 < 2000u) ? (kso_sin32((uint32_t)(cprog / 8)) * 1) / 127 : 0;
    for (int y = 16; y < 112; y += 4) kso_px(c, cx, y + cbob, true);

    /* follow-through: readout lags the pattern by one frame after morphs */
    int mi_shown = (t_in < (int)SETTLE_MS) ? prev_mi : mi;
    char mb[6];
    mode_str(mb, MODES[mi_shown][0], MODES[mi_shown][1]);
    kso_draw_text(c, 1, 118, "(n,m)=", true);
    kso_draw_text(c, 35, 118, mb, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
