// Animation: balanced
/*
 * PoC 25 — "Dial" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode (~10 fps while active). wpm maps monotonically onto a 180
 * degree scale, clamped at 150. The needle carries a tremble while typing, so
 * a constant speed still renders a moving gauge.
 *
 * Left:  180 degree speedometer, ticks, 0/75/150 labels and a needle.
 * Right: vertical segment ladder, big WPM digits and the layer name.
 *
 * Motion: easing family = ease-out for the needle (300 ms into each new
 *         target, replacing constant-step chasing). HERO = speedometer
 *         needle; SUPPORT = segment ladder (next cell breathes via Bayer
 *         dither on a 400 ms cycle); TEXTURE = needle tremble and live
 *         marker (sine loops). Anticipation: for the first 100 ms after the
 *         target changes the needle counter-moves 1 quarter step away from
 *         it. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the needle; the ladder chase cell fades via 4x4 Bayer
 * ordered dithering. All durations are multiples of 100 ms.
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

#define DL_CX   32
#define DL_CY   68
#define DL_R    30                  /* scale radius, px */
#define DL_FULL 150                 /* full scale in wpm */
#define DL_Q    64                  /* needle travel in quarter steps */

static int dl_steps;                /* eased needle position, 0..DL_Q */
static int dl_from;                 /* position when the current ease started */
static int dl_target_q;             /* target of the current ease */
static uint32_t dl_start;           /* when the current ease started */

/* Needle position 0..DL_Q from wpm, clamped at full scale. */
static int dl_target(const kso_state_t *s) {
    int w = (int)s->wpm;
    if (w > DL_FULL) w = DL_FULL;
    return w * DL_Q / DL_FULL;
}

/* Needle easing: 300 ms ease-out into each new target, so the needle
 * decelerates into place instead of chasing with constant-size steps. */
static int dl_needle(const kso_state_t *s) {
    int target = dl_target(s);
    if (target != dl_target_q) {
        dl_from = dl_steps;
        dl_target_q = target;
        dl_start = s->now_ms;
    }
    uint32_t el = s->now_ms - dl_start;
    if (el >= 300u) dl_steps = dl_target_q;
    else dl_steps = dl_from + (dl_target_q - dl_from) *
                    ease_out((int)(el * 256u / 300u)) / 256;
    return dl_steps;
}

/* Point on the half circle: q quarter steps walks left, top, right. */
static void dl_point(int q, int r, int *ox, int *oy) {
    uint32_t ph = 24u + (uint32_t)(q >> 2);         /* 16 steps = 180 degrees */
    int f = q & 3;
    int sn = (kso_sin32(ph) * (4 - f) + kso_sin32(ph + 1u) * f) / 4;
    int cs = (kso_sin32(ph + 8u) * (4 - f) + kso_sin32(ph + 9u) * f) / 4;
    *ox = DL_CX + sn * r / 127;
    *oy = DL_CY - cs * r / 127;
}

/* Tremble around the smoothed needle, scaled by typing speed.
 * Anticipation: for the first 100 ms after the target changes, the needle
 * counter-moves 1 quarter step away from the new target. */
static int dl_live(const kso_state_t *s, int base) {
    int w = (int)s->wpm;
    if (w > 120) w = 120;
    int q = base + kso_sin32(s->now_ms / 26u) * (1 + w / 60) / 127;
    uint32_t el = s->now_ms - dl_start;
    if (el < 100u && dl_target_q != dl_from) {
        q += dl_target_q > dl_from ? -1 : 1;
    }
    if (q < 0) return 0;
    return q > DL_Q ? DL_Q : q;
}

/* Filled part of the scale: one radial dash per quarter step reads as a band. */
static void dl_sweep(kso_canvas_t *c, int q) {
    int x0, y0, x1, y1;
    for (int p = 0; p <= q; p++) {
        dl_point(p, 26, &x0, &y0);
        dl_point(p, DL_R, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }
}

static void dl_left(kso_canvas_t *c, const kso_state_t *s) {
    int q = dl_live(s, dl_needle(s));
    int x0, y0, x1, y1;

    dl_sweep(c, q);
    for (int p = 0; p < DL_Q; p += 4) {                 /* empty scale and ticks */
        if (p < q) continue;
        dl_point(p, DL_R, &x0, &y0);
        dl_point(p + 4, DL_R, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        dl_point(p, 26, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    dl_point(q, 24, &x1, &y1);                          /* needle and hub */
    kso_line(c, DL_CX, DL_CY, x1, y1, true);
    kso_fill_circle(c, DL_CX, DL_CY, 2, true);

    kso_draw_text(c, 1, 72, "0", true);                 /* scale labels */
    kso_draw_text(c, 27, 24, "75", true);
    kso_draw_text(c, 45, 72, "150", true);
    kso_draw_text_centered(c, 32, 6, "SPEED", true);

    kso_hline(c, 2, 86, 60, true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 96, "WPM", true);
    kso_draw_text(c, 46, 96, n, true);
    kso_draw_text_centered(c, 32, 112, "0-150", true);
}

/* Two-by-two font blocks: one 5x7 glyph becomes a 10x14 readout. */
static void dl_big_char(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

static void dl_right(kso_canvas_t *c, const kso_state_t *s) {
    int w = (int)s->wpm;
    if (w > DL_FULL) w = DL_FULL;
    char n[4] = {
        (char)('0' + w / 100),
        (char)('0' + (w / 10) % 10),
        (char)('0' + w % 10),
        '\0'
    };
    for (int i = 0; i < 3; i++) dl_big_char(c, 16 + i * 12, 8, n[i]);
    kso_hline(c, 14, 34, 36, true);

    /* segment ladder: lit cells up to the speed; the cell above the level
     * breathes via Bayer dither on a 400 ms cycle instead of a hard blink */
    int lit = w * 10 / DL_FULL;
    if (lit > 10) lit = 10;
    uint32_t cyc = s->now_ms % 400u;
    int cop = cyc < 200u ? (int)(cyc * 16u / 200u) : (int)((400u - cyc) * 16u / 200u);
    for (int i = 0; i < 10; i++) {
        int y = 42 + i * 5;
        if (i < lit) kso_fill_rect(c, 6, y, 21, 4, true);
        else kso_rect(c, 6, y, 21, 4, true);
        if (i == lit) {
            for (int j = 0; j < 4; j++) {
                for (int k = 0; k < 21; k++) {
                    if (dither_on(6 + k, y + j, cop)) kso_px(c, 6 + k, y + j, true);
                }
            }
        }
    }
    /* live marker across the ladder, so a steady speed still pulses */
    int mark = lit * 5 + 42 + kso_sin32(s->now_ms / 26u) * 8 / 127;
    if (mark < 42) mark = 42;
    if (mark > 87) mark = 87;
    kso_hline(c, 4, mark, 25, true);

    kso_draw_text(c, 34, 42, "150", true);
    kso_draw_text(c, 34, 62, "75", true);
    kso_draw_text(c, 34, 82, "0", true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 106, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 118, "DIAL", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) dl_left(c, s);
    else dl_right(c, s);
}
