// Animation: always
/*
 * PoC 904 - "Spirograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a hypotrochoid (spirograph) drawn with integer-only trig.
 * A pen at offset d rides a circle of radius r rolling inside a fixed
 * circle of radius R:
 *     x = (R-r) cos t + d cos((R-r)/r t)
 *     y = (R-r) sin t - d sin((R-r)/r t)
 * kso_sin32 packs one turn into 32 phase steps, so sample i means t = i/32
 * turns; the second phase advances as phase1*(R-r)/r with integer division
 * (r guarded > 0). The curve closes after 32*r/gcd(R,r) samples (capped),
 * then the next (R,r,d) triple starts. Every frame is a pure function of
 * now_ms, so the harness can diff frames.
 *
 * Left:  the fixed outer circle, the rolling circle at the current angle,
 *        the curve growing as a polyline with a pen dot, plus a progress
 *        bar and the WPM readout.
 * Right: the same curve plotted as sparse dots inside a framed field,
 *        plus the "R=.. r=.. d=.." readout, progress percent, curve index.
 */
#include "oled_canvas.h"

#define SP_NTRIPLE 4
#define SP_SLOT_MS 7000u    /* wall-clock ms spent on one (R, r, d) triple */
#define SP_DRAW_MS 5600u    /* ms of the slot spent drawing the curve       */
#define SP_PCAP    384      /* cap on the closing period, in samples       */
#define SP_CX      32
#define SP_CY_L    62       /* curve centre on the left half  */
#define SP_CY_R    57       /* curve centre on the right half */

/* (R, r, d) triples; each has R <= 28 and (R-r)+d <= 27, so the pen stays
   inside the outer circle and the whole curve stays on the panel. */
static const int8_t SP_TRIPLE[SP_NTRIPLE][3] = {
    {27, 10,  8},
    {25,  9,  6},
    {28, 21, 14},
    {26, 14, 10},
};

static int sp_gcd(int a, int b) {
    while (b != 0) {
        int t = a % b;
        a = b;
        b = t;
    }
    return a;
}

/* Active triple plus how far the pen has travelled, all from now_ms. */
static void sp_params(uint32_t now_ms, int *idx, int *R, int *r, int *d,
                      int *period, int *prog) {
    int slot = (int)((now_ms / SP_SLOT_MS) % (uint32_t)SP_NTRIPLE);
    uint32_t within = now_ms % SP_SLOT_MS;
    *idx = slot;
    *R = SP_TRIPLE[slot][0];
    *r = SP_TRIPLE[slot][1];
    *d = SP_TRIPLE[slot][2];
    int g = sp_gcd(*R, *r);
    if (g < 1) g = 1;                       /* gcd of positives is never 0 */
    int p = (32 * (*r)) / g;                /* samples until the curve closes */
    if (p > SP_PCAP) p = SP_PCAP;
    if (p < 1) p = 1;
    *period = p;
    int pr = (int)((within * (uint32_t)p) / SP_DRAW_MS);
    if (pr > p) pr = p;
    if (pr < 0) pr = 0;
    *prog = pr;
}

/* Pen position relative to the curve centre, in pixels. Sample i means
   t = i/32 turns; phase2 = phase1*(R-r)/r with integer division. */
static void sp_point(int R, int r, int d, int i, int *x, int *y) {
    int ph1 = i;                                /* kso_sin32 masks mod 32 */
    int ph2 = 0;
    if (r > 0) ph2 = (i * (R - r)) / r;         /* guard r > 0 */
    int ct1 = kso_sin32((uint32_t)ph1 + 8u);    /* cos t  */
    int st1 = kso_sin32((uint32_t)ph1);         /* sin t  */
    int ct2 = kso_sin32((uint32_t)ph2 + 8u);    /* cos kt */
    int st2 = kso_sin32((uint32_t)ph2);          /* sin kt */
    *x = ((R - r) * ct1 + d * ct2) / 127;
    *y = ((R - r) * st1 - d * st2) / 127;
}

/* Circle outline as 64 chords through the 32-step sine table. */
static void sp_circle(kso_canvas_t *c, int cx, int cy, int rad) {
    if (rad < 1) rad = 1;
    int px = 0, py = 0;
    for (int a = 0; a <= 64; a++) {
        int ph = a / 2;                         /* 0..32, sin32 wraps at 32 */
        int x = cx + (rad * kso_sin32((uint32_t)ph + 8u)) / 127;
        int y = cy - (rad * kso_sin32((uint32_t)ph)) / 127;
        if (a > 0) kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

/* Append the decimal digits of v at p, return the new end. */
static char *sp_put_u(char *p, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) tmp[n++] = '0';
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    while (n > 0) *p++ = tmp[--n];
    return p;
}

static void sp_render_left(kso_canvas_t *c, const kso_state_t *s) {
    int idx, R, r, d, period, prog;
    sp_params(s->now_ms, &idx, &R, &r, &d, &period, &prog);

    kso_draw_text_centered(c, SP_CX, 2, "SPIRO", true);

    /* fixed outer circle of radius R */
    sp_circle(c, SP_CX, SP_CY_L, R);

    /* rolling circle of radius r at the current pen angle t = prog/32 */
    int ccx = SP_CX + ((R - r) * kso_sin32((uint32_t)prog + 8u)) / 127;
    int ccy = SP_CY_L - ((R - r) * kso_sin32((uint32_t)prog)) / 127;
    sp_circle(c, ccx, ccy, r);

    /* curve so far: polyline from sample 0 up to prog */
    int px = SP_CX, py = SP_CY_L;
    for (int i = 0; i <= prog; i++) {
        int x, y;
        sp_point(R, r, d, i, &x, &y);
        int sx = SP_CX + x;
        int sy = SP_CY_L - y;
        if (i > 0) kso_line(c, px, py, sx, sy, true);
        px = sx;
        py = sy;
    }
    /* pen dot, fatter while typing hard */
    int pen = s->wpm > 80 ? 2 : 1;
    kso_fill_circle(c, px, py, pen, true);

    /* footer: curve index, progress bar, WPM */
    char buf[20];
    char *p = buf;
    *p++ = 'T';
    *p++ = (char)('1' + idx);
    *p++ = '/';
    *p++ = (char)('0' + SP_NTRIPLE);
    *p = '\0';
    kso_draw_text_centered(c, SP_CX, 98, buf, true);

    kso_rect(c, 6, 108, 52, 8, true);
    int fw = (prog * 50) / period;              /* period >= 1 in sp_params */
    if (fw > 50) fw = 50;
    if (fw > 0) kso_fill_rect(c, 7, 109, fw, 6, true);

    p = buf;
    *p++ = 'W'; *p++ = 'P'; *p++ = 'M'; *p++ = ' ';
    p = sp_put_u(p, (uint32_t)s->wpm);
    *p = '\0';
    kso_draw_text_centered(c, SP_CX, 120, buf, true);
}

static void sp_render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx, R, r, d, period, prog;
    sp_params(s->now_ms, &idx, &R, &r, &d, &period, &prog);

    kso_draw_text_centered(c, SP_CX, 2, "DOTS", true);
    kso_rect(c, 1, 11, 62, 92, true);           /* dot field: y 11..102 */

    /* same curve as sparse dots; typing fast plots them denser */
    int stride = s->wpm > 60 ? 2 : 3;
    for (int i = 0; i <= prog; i += stride) {
        int x, y;
        sp_point(R, r, d, i, &x, &y);
        kso_px(c, SP_CX + x, SP_CY_R - y, true);
    }
    /* pen dot on the newest sample, plus a centre marker */
    int x, y;
    sp_point(R, r, d, prog, &x, &y);
    kso_fill_circle(c, SP_CX + x, SP_CY_R - y, 1, true);
    kso_px(c, SP_CX, SP_CY_R, true);

    /* readout: R=.. r=.., d=.. plus progress %, then the curve index */
    char buf[20];
    char *p = buf;
    *p++ = 'R'; *p++ = '=';
    p = sp_put_u(p, (uint32_t)R);
    *p++ = ' '; *p++ = 'r'; *p++ = '=';
    p = sp_put_u(p, (uint32_t)r);
    *p = '\0';
    kso_draw_text_centered(c, SP_CX, 105, buf, true);

    p = buf;
    *p++ = 'd'; *p++ = '=';
    p = sp_put_u(p, (uint32_t)d);
    *p++ = ' ';
    int pct = (prog * 100) / period;             /* period >= 1 */
    p = sp_put_u(p, (uint32_t)pct);
    *p++ = '%';
    *p = '\0';
    kso_draw_text_centered(c, SP_CX, 113, buf, true);

    p = buf;
    *p++ = 'T';
    *p++ = (char)('1' + idx);
    *p++ = '/';
    *p++ = (char)('0' + SP_NTRIPLE);
    *p = '\0';
    kso_draw_text_centered(c, SP_CX, 121, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) sp_render_left(c, s);
    else sp_render_right(c, s);
}
