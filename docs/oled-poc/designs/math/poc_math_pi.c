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
 *        solid, the trail dithers out through the Bayer matrix.
 * Right: an odometer — a framed 10-digit window into pi whose start offset
 *        advances one digit every 500 ms, a sweeping scan line, the offset
 *        counter "d=..", a progress bar, a WPM readout and the layer name.
 *
 * Motion: each rain head glyph lands with ease-out (slides down from one row
 *   above, decelerating into place) instead of teleporting row to row — the
 *   HERO fall. Trails ghost-fade through Bayer by age (16-3k) instead of the
 *   old parity lattice (TEXTURE + follow-through). Columns are staggered
 *   (i%5)*100 ms apart, capped at 400 ms. The odometer roll is a crossfade:
 *   the old window fades out through Bayer with ease-in over 200 ms while
 *   the new window slides in from 3 px right with ease-out over 200 ms
 *   (overlapping 100 ms). The scan line sweeps with ease-in-out over 2000 ms
 *   plus a 200 ms hold; ANTICIPATION: it retracts 1 px during the last
 *   100 ms of the cycle. FOLLOW-THROUGH: the d= counter lags 100 ms.
 *   TEXTURE: the odometer frame corners breathe through Bayer on a 6.4 s
 *   loop. All beats quantized to 100 ms; per-column fall rates stay linear
 *   (continuous rain loop).
 */
#include "oled_canvas.h"

#define PI_LEN  128u                 /* digits baked into PI_DIGITS */
#define COLS    8                    /* rain columns */
#define ROW_H   14                   /* glyph rows: 7 px glyph + 7 px gap */
#define ROWS    9                    /* head slots before the wrap */
#define ODO_WIN 10                   /* odometer window width, digits */
#define ODO_MS  500u                 /* ms per odometer digit step */

/* First 128 decimal digits of pi, leading 3 included. */
static const char PI_DIGITS[PI_LEN + 1u] =
    "3141592653" "5897932384" "6264338327" "9502884197" "1693993751"
    "0582097494" "4592307816" "4062862089" "9862803482" "5342117067"
    "9821480865" "1328230664" "70938446";

_Static_assert(sizeof PI_DIGITS == PI_LEN + 1u, "PI_DIGITS must hold exactly 128 digits");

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

/* One 5x7 digit glyph plotted through the Bayer matrix at `level`. */
static void glyph_fade(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < (unsigned char)'0' || u > (unsigned char)'9') u = (unsigned char)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if ((bits & (uint8_t)(1u << row)) == 0u) continue;
            px_fade(c, x + col, y + row, level);
        }
    }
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
        /* stagger: column i leads by (i%5)*100 ms, capped at 400 ms */
        int head = (int)(((now + (uint32_t)(i % 5) * 100u) / (uint32_t)step)
                         % (uint32_t)ROWS);
        int x = 2 + i * 8;
        int col_base = i * 29;
        /* eased landing progress of the head glyph within its step */
        int prog = (int)((now % (uint32_t)step) * 256u / (uint32_t)step);
        for (int k = 0; k <= trail; k++) {
            int row = head - k;
            int y = row * ROW_H - ROW_H;
            if (k == 0) {
                /* HERO: head glyph lands with ease-out from one row above */
                y -= ROW_H - (ROW_H * ease_out(prog)) / 256;
            }
            if (y >= (int)KSO_HEIGHT || y + 7 <= 0) continue;
            /* The digit index follows the absolute row, so one column reads
               as a continuous run of pi; the uint32 wrap keeps % PI_LEN exact
               because 2^32 is a multiple of 128. */
            uint32_t idx = (uint32_t)(col_base + row) % PI_LEN;
            if (k == 0) kso_draw_char(c, x, y, PI_DIGITS[idx], true);
            else glyph_fade(c, x, y, PI_DIGITS[idx], 16 - k * 3);
        }
    }
    kso_draw_text_centered(c, 32, 116, "PI RAIN", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t maxd = PI_LEN - ODO_WIN;            /* 118 */
    uint32_t d = (now / ODO_MS) % maxd;         /* window start digit */
    /* follow-through: the d= counter lags 100 ms */
    uint32_t d_lag = ((now - 100u) / ODO_MS) % maxd;
    uint32_t d_prev = (d == 0u) ? maxd - 1u : d - 1u;
    uint32_t t_o = now % ODO_MS;

    char win[ODO_WIN + 1];
    for (int i = 0; i < ODO_WIN; i++) {
        win[i] = PI_DIGITS[(d + (uint32_t)i) % PI_LEN];
    }
    win[ODO_WIN] = '\0';
    char win_prev[ODO_WIN + 1];
    for (int i = 0; i < ODO_WIN; i++) {
        win_prev[i] = PI_DIGITS[(d_prev + (uint32_t)i) % PI_LEN];
    }
    win_prev[ODO_WIN] = '\0';

    kso_draw_text_centered(c, 32, 2, "PI", true);
    kso_round_rect(c, 1, 14, 62, 26, 4, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(now / 200u) * 4) / 127;
    px_fade(c, 2, 15, clevel);
    px_fade(c, 61, 15, clevel);
    px_fade(c, 2, 38, clevel);
    px_fade(c, 61, 38, clevel);

    /* odometer roll: old window fades out through Bayer with ease-in over
     * 200 ms while the new window slides in from 3 px right with ease-out
     * over 200 ms (overlapping crossfade, reads at 10 fps) */
    int w = ODO_WIN * 6 - 1;
    if (t_o < 200u) {
        int lvl = 16 - (ease_in((int)(t_o * 256u / 200u)) * 16) / 256;
        if (lvl > 0) draw_text_fade(c, 32 - w / 2, 23, win_prev, lvl);
    }
    if (t_o >= 100u && t_o < 300u) {
        int prog = (int)((t_o - 100u) * 256u / 200u);
        int lvl = (ease_out(prog) * 16) / 256;
        int xoff = 3 - (3 * ease_out(prog)) / 256;
        if (lvl > 0) draw_text_fade(c, 32 - w / 2 + xoff, 23, win, lvl);
    } else if (t_o >= 300u) {
        kso_draw_text_centered(c, 32, 23, win, true);
    }

    /* scan line: ease-in-out sweep over 2000 ms + 200 ms hold; anticipation:
     * retracts 1 px during the last 100 ms of the 2200 ms cycle */
    uint32_t cyc2 = now % 2200u;
    int sprog = (cyc2 < 2000u) ? (int)(cyc2 * 256u / 2000u) : 256;
    int sx = 3 + (57 * ease_in_out(sprog)) / 256;
    if (cyc2 >= 2100u) sx -= 1;
    for (int y = 16; y < 38; y += 2) kso_px(c, sx, y, true);

    /* Offset counter "d=.." (lagged 100 ms). */
    char buf[16];
    buf[0] = 'd';
    buf[1] = '=';
    int n = u32_dec(buf + 2, d_lag);
    buf[2 + n] = '\0';
    kso_draw_text(c, 2, 48, buf, true);

    /* Progress bar: how far the window has travelled through pi
     * (telemetry: stays linear). */
    kso_rect(c, 2, 60, 60, 6, true);
    int fill = (int)(58u * d / maxd);
    if (fill > 0) kso_fill_rect(c, 3, 61, fill, 4, true);

    /* WPM readout and the layer line at the bottom. */
    char wbuf[6];
    int m = u32_dec(wbuf, s->wpm);
    wbuf[m] = '\0';
    kso_draw_text(c, 2, 74, "WPM", true);
    kso_draw_text(c, 26, 74, wbuf, true);
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 116, s->layer_name, now, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
