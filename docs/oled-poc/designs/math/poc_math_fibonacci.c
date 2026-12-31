// Animation: balanced
/*
 * PoC 921 - "Fibonacci Spiral" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a few redraws per second while awake. The classic
 * Fibonacci tiling grows one square per 0.8 s of now_ms - sides
 * 1,1,2,3,5,8,13,21 packed into a 21x34 portrait box, drawn at 2x - and each
 * square carries its quarter-circle arc, so the golden spiral draws itself
 * square by square and restarts after the 8th. All motion is a pure
 * function of (state, now_ms): the newest square blinks, its arc grows with
 * the elapsed fraction of the step, and a pen hand rides the arc tip.
 *
 * Left:  the growing tiling - square outlines, quarter arcs, the F number
 *        inside squares of side >= 5, a dashed frame around the full box,
 *        progress pips and the newest term.
 * Right: the sequence "1 1 2 3 5 / 8 13 21" with a marker on the newest
 *        term, F(k+1)/F(k) in milli beside the PHI limit 1618, a ratio bar
 *        with a sweeping ping, and a scrolling recurrence marquee.
 */
#include "oled_canvas.h"

#define STEP_MS 800u   /* one new square every 0.8 s */
#define N_SQ    8u     /* squares F1..F8, then the cycle restarts */
#define SCALE   2      /* tiling units -> pixels */
#define XOFF    11     /* centers the 21x34 box: (64 - 21*2) / 2 */
#define YOFF    14

/* Squares of the spiral tiling in 21x34 portrait tiling units {x, y, side},
 * F1..F8: each square is glued to the long side of the previous rectangle,
 * always turning the same way, so the box stays 21 wide and 34 tall. */
static const uint8_t SQ[N_SQ][3] = {
    {15,24,1}, {15,25,1}, {13,24,2}, {13,21,3},
    {16,21,5}, {13,26,8}, {0,21,13}, {0,0,21}
};

/* Quarter arc of each square: center {cx, cy} (a corner of that square) and
 * start phase p0; the arc sweeps 8 phase steps (a quarter turn) from p0, so
 * consecutive arcs share an endpoint and chain into one spiral. */
static const uint8_t ARC[N_SQ][3] = {
    {16,24,8}, {15,25,0}, {15,24,8}, {16,24,16},
    {16,26,24}, {13,26,0}, {13,21,8}, {21,21,16}
};

/* F(0..9) = 0,1,1,2,3,5,8,13,21,34. */
static const uint8_t FIBV[10] = {0,1,1,2,3,5,8,13,21,34};

static int sx(int u) { return XOFF + SCALE * u; }
static int sy(int u) { return YOFF + SCALE * u; }

/* Unsigned decimal readout. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Four-digit milli value, e.g. 1618 for phi*1000. */
static void milli4(kso_canvas_t *c, int x, int y, int v) {
    char b[5];
    b[0] = (char)('0' + (v / 1000) % 10);
    b[1] = (char)('0' + (v / 100) % 10);
    b[2] = (char)('0' + (v / 10) % 10);
    b[3] = (char)('0' + v % 10);
    b[4] = '\0';
    kso_draw_text(c, x, y, b, true);
}

/* Quarter arc of square i. frac in 0..256 limits how much of the quarter is
 * drawn (the newest square grows); consecutive phase points are joined with
 * lines so the big arcs stay solid instead of dotted. */
static void draw_arc(kso_canvas_t *c, int i, int frac) {
    int cx = sx((int)ARC[i][0]);
    int cy = sy((int)ARC[i][1]);
    int r = SCALE * (int)SQ[i][2];
    int p0 = (int)ARC[i][2];
    int steps = (frac * 8) / 256;            /* 0..8 phase steps */
    int lx = 0, ly = 0;
    for (int k = 0; k <= steps; k++) {
        uint32_t p = (uint32_t)(p0 + k);
        int x = cx + (r * kso_sin32(p + 8u)) / 127;   /* cos(p) = sin(p+8) */
        int y = cy + (r * kso_sin32(p)) / 127;
        if (k == 0) kso_px(c, x, y, true);
        else kso_line(c, lx, ly, x, y, true);
        lx = x; ly = y;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int idx = (int)((t / STEP_MS) % N_SQ);            /* newest square */
    int frac = (int)((t % STEP_MS) * 256u / STEP_MS);   /* 0..255 in-step */
    bool blink = (t % STEP_MS) < (STEP_MS / 2u);

    kso_draw_text_centered(c, 32, 2, "FIB SPIRAL", true);

    /* dashed frame around the full 21x34 box */
    for (int x = XOFF; x < XOFF + 21 * SCALE; x += 2) {
        kso_px(c, x, YOFF, true);
        kso_px(c, x, YOFF + 34 * SCALE - 1, true);
    }
    for (int y = YOFF; y < YOFF + 34 * SCALE; y += 2) {
        kso_px(c, XOFF, y, true);
        kso_px(c, XOFF + 21 * SCALE - 1, y, true);
    }

    for (int i = 0; i <= idx; i++) {
        int x0 = sx((int)SQ[i][0]);
        int y0 = sy((int)SQ[i][1]);
        int w = SCALE * (int)SQ[i][2];
        bool newest = (i == idx);
        kso_rect(c, x0, y0, w, w, !newest || blink);
        draw_arc(c, i, newest ? frac : 256);
        if (newest) {
            /* pen hand from the arc center out to the current arc tip */
            int cx = sx((int)ARC[i][0]);
            int cy = sy((int)ARC[i][1]);
            int r = SCALE * (int)SQ[i][2];
            uint32_t p = (uint32_t)((int)ARC[i][2] + (frac * 8) / 256);
            int tx = cx + (r * kso_sin32(p + 8u)) / 127;
            int ty = cy + (r * kso_sin32(p)) / 127;
            kso_line(c, cx, cy, tx, ty, true);
            kso_fill_circle(c, cx, cy, 1, true);
        }
        if (SQ[i][2] >= 5) {   /* the F number fits inside the big squares */
            char buf[3];
            uint32_t v = FIBV[i + 1];
            if (v >= 10u) {
                buf[0] = (char)('0' + (v / 10u) % 10u);
                buf[1] = (char)('0' + v % 10u);
            } else {
                buf[0] = (char)('0' + v);
                buf[1] = '\0';
            }
            buf[2] = '\0';
            kso_draw_text_centered(c, x0 + w / 2, y0 + (w - 7) / 2, buf, true);
        }
    }

    /* progress pips, one per square of the cycle */
    for (int i = 0; i < (int)N_SQ; i++) {
        int x = 6 + i * 7;
        if (i <= idx) kso_fill_rect(c, x, 92, 5, 5, true);
        else kso_rect(c, x, 92, 5, 5, true);
    }
    kso_draw_text(c, 4, 104, "NEW", true);
    draw_u32(c, 26, 104, FIBV[idx + 1]);
    kso_draw_text_centered(c, 32, 116, "STEP 0.8S", true);
}

#define BAR_X0 4
#define BAR_X1 60
#define BAR_LO 1000
#define BAR_HI 2100

/* milli ratio -> bar pixel x; ratio is always within [BAR_LO, BAR_HI] */
static int bar_x(int v) {
    return BAR_X0 + (v - BAR_LO) * (BAR_X1 - BAR_X0) / (BAR_HI - BAR_LO);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int idx = (int)((t / STEP_MS) % N_SQ);
    int k = idx + 1;                                   /* newest term F(k) */
    int ratio = (int)(FIBV[k + 1] * 1000u / FIBV[k]);  /* F(k+1)/F(k) in milli */

    kso_draw_text_centered(c, 32, 2, "FIB RATIO", true);
    kso_draw_text(c, 8, 14, "1 1 2 3 5", true);
    kso_draw_text(c, 8, 24, "8 13 21", true);
    kso_draw_text(c, 1, k <= 5 ? 14 : 24, ">", true);  /* marker on F(k) */
    kso_hline(c, 2, 36, 60, true);

    kso_draw_text(c, 4, 42, "PHI", true);
    milli4(c, 28, 42, 1618);                          /* phi * 1000 */
    kso_draw_text(c, 4, 54, "RAT", true);
    milli4(c, 28, 54, ratio);
    kso_draw_text(c, 4, 66, "K=", true);
    draw_u32(c, 16, 66, (uint32_t)k);
    kso_draw_text(c, 28, 66, "F=", true);
    draw_u32(c, 40, 66, FIBV[k]);

    /* ratio bar: track, PHI tick, current-ratio marker, sweeping ping */
    int y = 80;
    kso_hline(c, BAR_X0, y, BAR_X1 - BAR_X0 + 1, true);
    kso_vline(c, bar_x(1618), y - 3, 7, true);
    kso_fill_rect(c, bar_x(ratio), y - 4, 2, 9, true);
    int xp = BAR_X0 + (int)((t / 40u) % (uint32_t)(BAR_X1 - BAR_X0 + 1));
    kso_fill_rect(c, xp, y - 1, 2, 3, true);

    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 96,
                              "F(N)=F(N-1)+F(N-2) PHI=1.618", t, true);
    kso_draw_text(c, 4, 110, "WPM", true);
    draw_u32(c, 28, 110, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
