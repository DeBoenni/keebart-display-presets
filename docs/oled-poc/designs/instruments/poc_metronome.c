// Animation: balanced
/*
 * PoC 24 — "Metronome" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode (~10 fps while active). Tempo follows wpm: 60 BPM at rest,
 * 160 BPM flat out. The arm angle is now_ms modulo the beat period, so the
 * sweep never stops and a frame is a pure function of the clock.
 *
 * Left:  metronome body, swinging arm, tick arc and beat dots.
 * Right: beat counter, BPM readout, beat cells and a phase bar.
 *
 * Motion: the arm swing is a true pendulum sine (natural ease at both
 *         extremes — the arc layer); ease-out drives the beat-cell pop.
 *         HERO = swinging arm; SUPPORT = beat cells (200 ms ease-out pop,
 *         100 ms Bayer-dithered fade at the beat end); TEXTURE = phase bar
 *         (continuous progress, intentionally linear). Anticipation: the
 *         weight pulls in 1 px during the 100 ms before each swing reversal.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * The arm is a pendulum sine (natural easing at the extremes); ease-out
 * drives the beat-cell pop and Bayer dithering fades the cells out.
 * All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define MN_CX  32
#define MN_CY  24
#define MN_R   72                   /* scale arc radius, px */
#define MN_ARM 62                   /* arm length, px */

/* Tempo 60..160 BPM from wpm; the result never divides by wpm. */
static int mn_bpm(const kso_state_t *s) {
    int w = (int)s->wpm;
    if (w > 150) w = 150;
    return 60 + w * 100 / 150;
}

/* Beat period in ms: 1000 at rest, 375 at 160 BPM. Never zero. */
static uint32_t mn_period(const kso_state_t *s) {
    return (uint32_t)(60000 / mn_bpm(s));
}

/* Point on the swing: val is -127..127, r the radius around the pivot. */
static void mn_point(int val, int r, int *ox, int *oy) {
    int reach = 21 * r / MN_R;                  /* lateral reach at this radius */
    int drop = val * val * 6 / 16129;           /* cosine falloff, 0..6 px */
    *ox = MN_CX + val * reach / 127;
    *oy = MN_CY + r - drop;
}

static void mn_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = mn_period(s);
    uint32_t phase = (s->now_ms % period) * 32u / period;
    int swing = kso_sin32(phase);
    int px, py, qx, qy;

    kso_line(c, MN_CX, 8, 1, 110, true);                /* body: apex and sides */
    kso_line(c, MN_CX, 8, 62, 110, true);
    kso_line(c, 1, 110, 62, 110, true);

    mn_point(-127, MN_R, &px, &py);                     /* scale arc as chords */
    for (int k = 1; k <= 6; k++) {
        mn_point(-127 + k * 42, MN_R, &qx, &qy);
        kso_line(c, px, py, qx, qy, true);
        px = qx; py = qy;
    }
    for (int k = 0; k <= 6; k++) {                      /* radial ticks, inward */
        int val = -127 + k * 42;
        mn_point(val, MN_R, &px, &py);
        mn_point(val, MN_R - 8, &qx, &qy);
        kso_line(c, px, py, qx, qy, true);
    }

    for (int k = 0; k <= 6; k++) {                      /* beat dots on the arc */
        mn_point(-127 + k * 42, MN_R + 4, &px, &py);
        kso_px(c, px, py, true);
    }
    int idx = (swing + 127) * 6 / 254;                  /* nearest dot to the arm */
    mn_point(-127 + idx * 42, MN_R + 4, &px, &py);
    kso_fill_circle(c, px, py, 1, true);

    mn_point(swing, MN_ARM, &qx, &qy);                  /* arm and weight */
    kso_line(c, MN_CX, MN_CY, qx, qy, true);
    /* Anticipation: during the 100 ms before the swing reverses at an
     * extreme, the weight pulls in 1 px (counter-move before the turn). */
    uint32_t ph_ms = s->now_ms % period;
    uint32_t e1 = period / 4u;
    uint32_t e2 = 3u * period / 4u;
    uint32_t d1 = ph_ms > e1 ? ph_ms - e1 : e1 - ph_ms;
    uint32_t d2 = ph_ms > e2 ? ph_ms - e2 : e2 - ph_ms;
    uint32_t d3 = (period - ph_ms) + e1;   /* wrap past the period end */
    uint32_t dmin = d1 < d2 ? d1 : d2;
    if (d3 < dmin) dmin = d3;
    if (dmin < 100u) kso_fill_rect(c, qx - 2, qy - 2, 5, 4, true);
    else kso_fill_rect(c, qx - 2, qy - 3, 5, 6, true);
    kso_fill_circle(c, MN_CX, MN_CY, 2, true);

    kso_draw_text_centered(c, 32, 114, "METRO", true);
}

static void mn_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = mn_period(s);
    uint32_t phase = (s->now_ms % period) * 32u / period;
    int beat = (int)((s->now_ms / period) % 100u);      /* bounded counter, 0..99 */
    int bpm = mn_bpm(s);

    char t[4] = {
        (char)('0' + bpm / 100),
        (char)('0' + (bpm / 10) % 10),
        (char)('0' + bpm % 10),
        '\0'
    };
    kso_draw_text(c, 2, 2, "BPM", true);
    kso_draw_text(c, 26, 2, t, true);

    char b[3] = {(char)('0' + beat / 10), (char)('0' + beat % 10), '\0'};
    kso_draw_text(c, 2, 16, "BEAT", true);
    kso_draw_text(c, 32, 16, b, true);

    /* one cell per beat: 200 ms ease-out pop at the beat start, solid through
     * the middle, then a 100 ms Bayer-dithered fade at the beat end
     * (follow-through) */
    uint32_t into = s->now_ms % period;
    for (int i = 0; i < 4; i++) {
        bool current = (beat & 3) == i;
        kso_rect(c, 4 + i * 14, 30, 13, 14, true);
        if (!current) continue;
        if (into < 200u) {
            int g = ease_out((int)(into * 256u / 200u));
            int fw = 13 * g / 256;
            int fh = 14 * g / 256;
            if (fw > 0 && fh > 0) {
                kso_fill_rect(c, 4 + i * 14 + (13 - fw) / 2,
                              30 + (14 - fh) / 2, fw, fh, true);
            }
        } else if (into + 100u >= period) {
            int op = (int)((period - into) * 16u / 100u);
            for (int j = 0; j < 14; j++) {
                for (int k = 0; k < 13; k++) {
                    if (dither_on(4 + i * 14 + k, 30 + j, op)) {
                        kso_px(c, 4 + i * 14 + k, 30 + j, true);
                    }
                }
            }
        } else {
            kso_fill_rect(c, 4 + i * 14, 30, 13, 14, true);
        }
    }

    kso_rect(c, 4, 50, 56, 14, true);                   /* phase bar */
    int fill = (int)(phase * 52u / 32u);
    if (fill > 0) kso_fill_rect(c, 6, 52, fill, 10, true);
    for (int i = 0; i < 4; i++) {
        kso_vline(c, 4 + i * 13, 66, 3, true);          /* beat divisions */
    }

    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 78, "WPM", true);
    kso_draw_text(c, 30, 78, n, true);

    kso_hline(c, 2, 94, 60, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 100, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 114, "TEMPO", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) mn_left(c, s);
    else mn_right(c, s);
}
