// Animation: balanced
/*
 * PoC 921 - "Fibonacci Spiral" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a few redraws per second while awake. The classic
 * Fibonacci tiling grows one square per 0.8 s of now_ms - sides
 * 1,1,2,3,5,8,13,21 packed into a 21x34 portrait box, drawn at 2x - and each
 * square carries its quarter-circle arc, so the golden spiral draws itself
 * square by square and restarts after the 8th. All motion is a pure
 * function of (state, now_ms): the newest square fades in, its arc grows
 * with the eased elapsed fraction of the step, and a pen hand rides the
 * arc tip.
 *
 * Left:  the growing tiling - square outlines, quarter arcs, the F number
 *        inside squares of side >= 5, a dashed frame around the full box,
 *        progress pips and the newest term.
 * Right: the sequence "1 1 2 3 5 / 8 13 21" with a marker on the newest
 *        term, F(k+1)/F(k) in milli beside the PHI limit 1618, a ratio bar
 *        with a sweeping ping, and a scrolling recurrence marquee.
 *
 * Motion: the arc growth fraction is ease-out (fast start, gentle settle)
 *   instead of linear — the HERO spiral draws itself organically. The
 *   robotic half-step blink is replaced by a 100 ms Bayer fade-in of the
 *   newest square. ANTICIPATION: during the last 100 ms of each step the
 *   pen hand retracts 1 px toward the arc centre before the next square.
 *   FOLLOW-THROUGH: the F-number label inside the newest square fades in
 *   through the Bayer matrix during the second half of the arc growth,
 *   landing with the arc. SUPPORT stagger: the progress pips re-reveal
 *   100 ms apart at each cycle start (capped at 500 ms); on the right half
 *   the ">" marker and the ratio-bar marker travel with ease-in-out plus a
 *   1 px sine arc, and the RAT readout lags one frame. TEXTURE: the dashed
 *   frame breathes through the Bayer matrix on a 6.4 s loop. All beats
 *   quantized to 100 ms.
 */
#include "oled_canvas.h"

#define STEP_MS 800u   /* one new square every 0.8 s */
#define N_SQ    8u     /* squares F1..F8, then the cycle restarts */
#define SCALE   2      /* tiling units -> pixels */
#define XOFF    11     /* centers the 21x34 box: (64 - 21*2) / 2 */
#define YOFF    14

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

/* Dithered text: every font pixel through the Bayer matrix at `level`. */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = (unsigned char)'?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) px_fade(c, x + col, y + row, level);
            }
        }
    }
}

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
    int t_in = (int)(t % STEP_MS);
    /* HERO: eased arc growth — ease-out instead of a linear fraction */
    int frac = ease_out(t_in * 256 / (int)STEP_MS);
    uint32_t cyc = t % (STEP_MS * N_SQ);              /* 6400 ms cycle */

    kso_draw_text_centered(c, 32, 2, "FIB SPIRAL", true);

    /* TEXTURE: dashed frame around the full 21x34 box, breathing through
     * the Bayer matrix on a 6.4 s loop */
    int flevel = 10 + (kso_sin32(t / 200u) * 4) / 127;   /* 6..14 */
    for (int x = XOFF; x < XOFF + 21 * SCALE; x += 2) {
        px_fade(c, x, YOFF, flevel);
        px_fade(c, x, YOFF + 34 * SCALE - 1, flevel);
    }
    for (int y = YOFF; y < YOFF + 34 * SCALE; y += 2) {
        px_fade(c, XOFF, y, flevel);
        px_fade(c, XOFF + 21 * SCALE - 1, y, flevel);
    }

    for (int i = 0; i <= idx; i++) {
        int x0 = sx((int)SQ[i][0]);
        int y0 = sy((int)SQ[i][1]);
        int w = SCALE * (int)SQ[i][2];
        bool newest = (i == idx);
        if (newest) {
            /* the robotic blink is replaced by a 100 ms Bayer fade-in */
            int lvl = (t_in < 100) ? (ease_out(t_in * 256 / 100) * 16) / 256 : 16;
            for (int xx = 0; xx < w; xx++) {
                px_fade(c, x0 + xx, y0, lvl);
                px_fade(c, x0 + xx, y0 + w - 1, lvl);
            }
            for (int yy = 0; yy < w; yy++) {
                px_fade(c, x0, y0 + yy, lvl);
                px_fade(c, x0 + w - 1, y0 + yy, lvl);
            }
        } else {
            kso_rect(c, x0, y0, w, w, true);
        }
        draw_arc(c, i, newest ? frac : 256);
        if (newest) {
            /* pen hand from the arc center out to the current arc tip.
             * Anticipation: retracts 1 px during the last 100 ms of the
             * step, before the next square starts. */
            int cx = sx((int)ARC[i][0]);
            int cy = sy((int)ARC[i][1]);
            int r = SCALE * (int)SQ[i][2];
            int pr = (t_in >= (int)(STEP_MS - 100u)) ? r - 1 : r;
            if (pr < 1) pr = 1;
            uint32_t p = (uint32_t)((int)ARC[i][2] + (frac * 8) / 256);
            int tx = cx + (pr * kso_sin32(p + 8u)) / 127;
            int ty = cy + (pr * kso_sin32(p)) / 127;
            kso_line(c, cx, cy, tx, ty, true);
            kso_fill_circle(c, cx, cy, 1, true);
        }
        if (SQ[i][2] >= 5) {   /* the F number fits inside the big squares */
            char buf[3];
            uint32_t v = FIBV[i + 1];
            int len;
            if (v >= 10u) {
                buf[0] = (char)('0' + (v / 10u) % 10u);
                buf[1] = (char)('0' + v % 10u);
                len = 2;
            } else {
                buf[0] = (char)('0' + v);
                len = 1;
            }
            buf[2] = '\0';
            int lx = x0 + w / 2 - (len * 6 - 1) / 2;
            int ly = y0 + (w - 7) / 2;
            if (newest) {
                /* follow-through: the label fades in through Bayer during
                 * the second half of the arc growth, landing with the arc */
                int lbl = (frac - 160) * 16 / 96;
                if (lbl < 0) lbl = 0;
                if (lbl > 16) lbl = 16;
                if (lbl > 0) draw_text_fade(c, lx, ly, buf, lbl);
            } else {
                kso_draw_text(c, lx, ly, buf, true);
            }
        }
    }

    /* progress pips, one per square of the cycle; SUPPORT stagger: they
     * re-reveal 100 ms apart at each cycle start, capped at 500 ms */
    for (int i = 0; i < (int)N_SQ; i++) {
        int st = i * 100;
        if (st > 500) st = 500;
        if (cyc < (uint32_t)st) continue;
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
    int t_in = (int)(t % STEP_MS);
    int k = idx + 1;                                   /* newest term F(k) */
    int ratio = (int)(FIBV[k + 1] * 1000u / FIBV[k]);  /* F(k+1)/F(k) in milli */
    int k_prev = (k == 1) ? (int)N_SQ : k - 1;
    int ratio_prev = (int)(FIBV[k_prev + 1] * 1000u / FIBV[k_prev]);
    int prog = (t_in < 200) ? (t_in * 256) / 200 : 256;

    kso_draw_text_centered(c, 32, 2, "FIB RATIO", true);
    kso_draw_text(c, 8, 14, "1 1 2 3 5", true);
    kso_draw_text(c, 8, 24, "8 13 21", true);
    /* SUPPORT: the ">" marker travels between rows with ease-in-out plus a
     * 1 px sine arc instead of jumping */
    int y_cur = (k <= 5) ? 14 : 24;
    int y_prev = (k_prev <= 5) ? 14 : 24;
    int my = y_prev + ((y_cur - y_prev) * ease_in_out(prog)) / 256;
    int marc = (k == 1) ? 0 : (kso_sin32((uint32_t)(prog / 8)) * 1) / 127;
    kso_draw_text(c, 1 + marc, my, ">", true);
    kso_hline(c, 2, 36, 60, true);

    kso_draw_text(c, 4, 42, "PHI", true);
    milli4(c, 28, 42, 1618);                          /* phi * 1000 */
    kso_draw_text(c, 4, 54, "RAT", true);
    /* follow-through: the RAT readout lags one frame behind the marker */
    milli4(c, 28, 54, (t_in < 100) ? ratio_prev : ratio);
    kso_draw_text(c, 4, 66, "K=", true);
    draw_u32(c, 16, 66, (uint32_t)k);
    kso_draw_text(c, 28, 66, "F=", true);
    draw_u32(c, 40, 66, FIBV[k]);

    /* ratio bar: track, PHI tick, current-ratio marker (eased travel),
     * sweeping ping (100 ms-quantized linear loop) */
    int y = 80;
    kso_hline(c, BAR_X0, y, BAR_X1 - BAR_X0 + 1, true);
    kso_vline(c, bar_x(1618), y - 3, 7, true);
    int mx = bar_x(ratio_prev) + ((bar_x(ratio) - bar_x(ratio_prev)) * ease_in_out(prog)) / 256;
    kso_fill_rect(c, mx, y - 4, 2, 9, true);
    int xp = BAR_X0 + (int)((t / 100u) % (uint32_t)(BAR_X1 - BAR_X0 + 1));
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
