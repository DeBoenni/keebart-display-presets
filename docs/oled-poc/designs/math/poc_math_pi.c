// Animation: balanced
/*
 * PoC 926 — "Pi digits" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: normal redraw cadence, every pixel a pure function of
 * (state, now_ms) — no state survives a frame. The first 128 decimal digits
 * of pi (leading 3 included) are baked in as one const string and both halves
 * index into it.
 *
 * Left:  matrix-style rain — 8 columns of pi digits falling on every other
 *        7 px row. Each column has its own speed and phase; the step time
 *        shrinks and the trail length grows with wpm. The head glyph is
 *        solid, the trail dithers out on an (x+y) parity lattice.
 * Right: an odometer — a framed 10-digit window into pi whose start offset
 *        advances one digit every 500 ms, a sweeping scan line, the offset
 *        counter "d=..", a progress bar, a WPM readout and the layer name.
 */
#include "oled_canvas.h"

#define PI_LEN  128u                 /* digits baked into PI_DIGITS */
#define COLS    8                    /* rain columns */
#define ROW_H   14                   /* glyph rows: 7 px glyph + 7 px gap */
#define ROWS    9                    /* head slots before the wrap */
#define ODO_WIN 10                   /* odometer window width, digits */

/* First 128 decimal digits of pi, leading 3 included. */
static const char PI_DIGITS[PI_LEN + 1u] =
    "3141592653" "5897932384" "6264338327" "9502884197" "1693993751"
    "0582097494" "4592307816" "4062862089" "9862803482" "5342117067"
    "9821480865" "1328230664" "70938446";

_Static_assert(sizeof PI_DIGITS == PI_LEN + 1u, "PI_DIGITS must hold exactly 128 digits");

/* One 5x7 digit glyph plotted with kso_px; mode 0 solid, modes 1..3 thinner. */
static void glyph(kso_canvas_t *c, int x, int y, char ch, int mode) {
    unsigned char u = (unsigned char)ch;
    if (u < (unsigned char)'0' || u > (unsigned char)'9') u = (unsigned char)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if ((bits & (uint8_t)(1u << row)) == 0u) continue;
            int px = x + col;
            int py = y + row;
            if (mode == 1 && ((px + py) & 1) != 0) continue;
            if (mode == 2 && ((px + py) & 3) != 0) continue;
            if (mode >= 3 && ((px + py) & 7) != 0) continue;
            kso_px(c, px, py, true);
        }
    }
}

/* u32 to decimal digits in out (no NUL); returns the digit count. */
static int u32_dec(char *out, uint32_t v) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    return n;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int base = 240 - (int)s->wpm * 2;          /* ms per row at wpm 0 */
    if (base < 50) base = 50;
    int trail = 2 + (int)s->wpm / 32;          /* longer trail when typing */
    if (trail > 5) trail = 5;

    for (int i = 0; i < COLS; i++) {
        int step = base + (i * 13) % 40;        /* per-column fall speed */
        int head = (int)((now / (uint32_t)step + (uint32_t)(i * 3)) % (uint32_t)ROWS);
        int x = 2 + i * 8;
        int col_base = i * 29;
        for (int k = 0; k <= trail; k++) {
            int row = head - k;
            int y = row * ROW_H - ROW_H;
            if (y >= (int)KSO_HEIGHT || y + 7 <= 0) continue;
            /* The digit index follows the absolute row, so one column reads
               as a continuous run of pi; the uint32 wrap keeps % PI_LEN exact
               because 2^32 is a multiple of 128. */
            uint32_t idx = (uint32_t)(col_base + row) % PI_LEN;
            glyph(c, x, y, PI_DIGITS[idx], k == 0 ? 0 : (k > 3 ? 3 : k));
        }
    }
    kso_draw_text_centered(c, 32, 116, "PI RAIN", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t maxd = PI_LEN - ODO_WIN;            /* 118 */
    uint32_t d = (now / 500u) % maxd;           /* window start digit */

    char win[ODO_WIN + 1];
    for (int i = 0; i < ODO_WIN; i++) {
        win[i] = PI_DIGITS[(d + (uint32_t)i) % PI_LEN];
    }
    win[ODO_WIN] = '\0';

    kso_draw_text_centered(c, 32, 2, "PI", true);
    kso_round_rect(c, 1, 14, 62, 26, 4, true);
    kso_draw_text_centered(c, 32, 23, win, true);

    /* Dotted scan line sweeping the window. */
    int sx = 3 + (int)((now / 40u) % 58u);
    for (int y = 16; y < 38; y += 2) kso_px(c, sx, y, true);

    /* Offset counter "d=..". */
    char buf[16];
    buf[0] = 'd';
    buf[1] = '=';
    int n = u32_dec(buf + 2, d);
    buf[2 + n] = '\0';
    kso_draw_text(c, 2, 48, buf, true);

    /* Progress bar: how far the window has travelled through pi. */
    kso_rect(c, 2, 60, 60, 6, true);
    int fill = (int)(58u * d / maxd);
    if (fill > 0) kso_fill_rect(c, 3, 61, fill, 4, true);

    /* WPM readout and the layer line at the bottom. */
    char w[6];
    int m = u32_dec(w, s->wpm);
    w[m] = '\0';
    kso_draw_text(c, 2, 74, "WPM", true);
    kso_draw_text(c, 26, 74, w, true);
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 116, s->layer_name, now, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
