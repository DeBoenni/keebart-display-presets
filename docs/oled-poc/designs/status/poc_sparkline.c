// Animation: balanced
/*
 * PoC 31 — "WPM Sparkline" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttles when idle. One WPM sample is
 * pushed into a 30-slot ring buffer per full second of now_ms, so the trace is
 * a 30 s window that scrolls on its own. A cursor sweeps the plot once per
 * second to show where the next sample lands.
 *
 * Left:  rolling trace with the cursor, min/avg/max rows below.
 * Right: current WPM at double size, trend arrow, buffer fill, next-sample bar.
 *
 * Motion: ease-out family for every discrete beat; linear phase is reserved
 *         for the continuous cursor sweep and next-sample bar (loops, per
 *         spec).
 *         Hero:    the newest trace segment — each second's sample draws in
 *                  from the previous point on an ease-out over 200 ms after
 *                  the rollover, and its 3x3 head marker Bayer-pops in on
 *                  the same curve.
 *         Support: the big WPM number dips 1 px for 100 ms (anticipation)
 *                  then slides up 2 px into place over 200 ms on each change;
 *                  the trend word Bayer-fades in 100 ms after a trend change
 *                  (follow-through); the newest buffer pip grows on an
 *                  ease-out over 200 ms.
 *         Texture: the cursor sweep (continuous loop).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define HIST 30                     /* samples on screen, one per second */
#define TRACE_X 3
#define TRACE_BASE 56               /* y of 0 WPM, inside the plot frame */
#define TRACE_SPAN 38               /* px between 0 and 120 WPM */

#define SP_SEG_MS   200u
#define SP_WPM_MS   200u
#define SP_FADE_MS  200u
#define SP_DELAY_MS 100u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

static void draw_text_fade_centered(kso_canvas_t *c, int cx, int y,
                                    const char *text, int level) {
    draw_text_fade(c, cx - kso_text_width(text) / 2, y, text, level);
}

static uint8_t hist[HIST];          /* ring buffer: WPM per second */
static uint8_t head;                /* next write slot */
static uint8_t fill;                /* samples collected, saturates at HIST */
static uint32_t last_sec;           /* last whole second with a sample */

/* Ring slot of sample i, where 0 is the oldest sample still on screen. */
static int sample_at(int i) {
    return (head + HIST - fill + i) % HIST;
}

/* Push one sample, but only when now_ms crosses a full second. */
static void sample_once(const kso_state_t *s) {
    uint32_t sec = s->now_ms / 1000u;
    if (sec == last_sec) return;
    last_sec = sec;
    hist[head] = s->wpm > 120u ? 120u : s->wpm;
    head = (uint8_t)((head + 1) % HIST);
    if (fill < HIST) fill++;
}

/* Newest sample against the previous one: 1 up, -1 down, 0 flat. */
static int trend_of(void) {
    if (fill < 2u) return 0;
    int prev = hist[(head + HIST - 2) % HIST];
    int last = hist[(head + HIST - 1) % HIST];
    if (last >= prev + 6) return 1;
    if (last + 6 <= prev) return -1;
    return 0;
}

/* min, mean and max over the samples collected so far. */
static void trace_stats(int *lo_out, int *avg_out, int *hi_out) {
    int lo = 255, hi = 0, sum = 0;
    for (int i = 0; i < fill; i++) {
        int v = hist[sample_at(i)];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        sum += v;
    }
    *lo_out = fill ? lo : 0;
    *avg_out = fill ? sum / (int)fill : 0;
    *hi_out = fill ? hi : 0;
}

/* Decimal text without leading zeros, clamped to three digits. */
static int fmt_num(char *buf, int v) {
    int n = 0;
    if (v > 999) v = 999;
    if (v < 0) v = 0;
    int div = v >= 100 ? 100 : (v >= 10 ? 10 : 1);
    for (; div > 0; div /= 10) buf[n++] = (char)('0' + (v / div) % 10);
    buf[n] = 0;
    return n;
}

/* A value at double size, centred: ten pixels per glyph, two between. */
static void big_number(kso_canvas_t *c, int y, int v) {
    char num[4];
    int n = fmt_num(num, v);
    int x0 = 32 - (n * 12 - 2) / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *cols = KSO_FONT_5X7[(unsigned char)num[i] - 32u];
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (cols[col] & (uint8_t)(1u << row))
                    kso_fill_rect(c, x0 + i * 12 + col * 2, y + row * 2, 2, 2, true);
    }
}

/* Direction chevron: up, down, or a level double dash. */
static void draw_arrow(kso_canvas_t *c, int x, int y, int dir) {
    if (dir == 0) {
        kso_hline(c, x, y + 4, 9, true);
        kso_hline(c, x, y + 8, 9, true);
        return;
    }
    int tip = dir > 0 ? y : y + 8;
    int base = dir > 0 ? y + 8 : y;
    kso_line(c, x, base, x + 5, tip, true);
    kso_line(c, x + 5, tip, x + 10, base, true);
    kso_vline(c, x + 5, dir > 0 ? y + 9 : y - 4, 4, true);
}

/* Label on the left, value flush right, one line. */
static void row_value(kso_canvas_t *c, int y, const char *label, int v) {
    char num[4];
    fmt_num(num, v);
    kso_draw_text(c, 3, y, label, true);
    kso_draw_text(c, 61 - kso_text_width(num), y, num, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "WPM SPARK", true);
    kso_rect(c, 2, 12, 60, 46, true);
    /* dotted midline: the 60 WPM reference */
    for (int x = 5; x < 61; x += 4) kso_px(c, x, 37, true);

    /* Hero: the newest segment draws in from the previous point on an
     * ease-out over 200 ms after each rollover; its head marker Bayer-pops. */
    uint32_t sph = s->now_ms % 1000u;
    int seg_p = 256;
    if (sph < SP_SEG_MS) seg_p = ease_out((int)(sph * 256u / SP_SEG_MS));

    int last_x = 0, last_y = 0;
    for (int i = 0; i < fill; i++) {
        int v = hist[sample_at(i)];
        int x = TRACE_X + i * 2;
        int y = TRACE_BASE - (v * TRACE_SPAN) / 120;
        bool newest = (i == (int)fill - 1);
        if (i == 0) {
            kso_px(c, x, y, true);
        } else if (newest && seg_p < 256) {
            int ex = last_x + (x - last_x) * seg_p / 256;
            int ey = last_y + (y - last_y) * seg_p / 256;
            kso_line(c, last_x, last_y, ex, ey, true);
            int level = (seg_p * 16) / 256;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++)
                    if (fade_hit(ex + dx, ey + dy, level)) kso_px(c, ex + dx, ey + dy, true);
            last_x = ex;
            last_y = ey;
            continue;
        } else {
            kso_line(c, last_x, last_y, x, y, true);
        }
        last_x = x;
        last_y = y;
    }
    if (fill > 0u && seg_p >= 256) kso_fill_rect(c, last_x - 1, last_y - 1, 3, 3, true);

    /* sampling cursor: sweeps the plot once per second in 100 ms steps,
     * then restarts (continuous loop: linear phase, per spec) */
    int cursor = TRACE_X + (int)((s->now_ms % 1000u) / 100u) * 6;
    for (int y = 14; y < 55; y += 2) kso_px(c, cursor, y, true);

    int lo, avg, hi;
    trace_stats(&lo, &avg, &hi);
    row_value(c, 64, "MIN", lo);
    row_value(c, 75, "AVG", avg);
    row_value(c, 86, "MAX", hi);

    kso_hline(c, 2, 98, 60, true);
    kso_draw_text_centered(c, 32, 104, "0-120 WPM", true);
    kso_draw_text_centered(c, 32, 116, "1S/SAMPLE", true);
}

/* WPM-change clock for the anticipation dip + slide. */
static struct {
    uint32_t wpm;
    uint32_t ms;
    uint8_t primed;
} wpm_trk;

/* Trend-change clock for the follow-through word fade. */
static struct {
    int dir;
    int prev;
    uint32_t ms;
    uint8_t primed;
} trend_trk;

static const char *trend_word(int dir) {
    return dir > 0 ? "TREND UP" : (dir < 0 ? "TREND DOWN" : "TREND FLAT");
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "CURRENT", true);

    /* Big WPM: 100 ms dip (anticipation), then slides up 2 px into place
     * over 200 ms on each change. */
    if (wpm_trk.primed == 0u || wpm_trk.wpm != s->wpm) {
        wpm_trk.wpm = s->wpm;
        wpm_trk.ms = s->now_ms;
        wpm_trk.primed = 1u;
    }
    uint32_t wage = s->now_ms - wpm_trk.ms;
    int dy = 0;
    if (wage < SP_DELAY_MS) dy = 1;
    else if (wage < SP_DELAY_MS + SP_WPM_MS) {
        int p = ease_out((int)((wage - SP_DELAY_MS) * 256u / SP_WPM_MS));
        dy = ((256 - p) * 2) / 256;
    }
    big_number(c, 12 + dy, s->wpm);

    /* Trend: the word Bayer-fades in 100 ms after a trend change
     * (follow-through); the arrow switches with the word. */
    int dir = trend_of();
    if (trend_trk.primed == 0u || trend_trk.dir != dir) {
        trend_trk.prev = trend_trk.primed ? trend_trk.dir : dir;
        trend_trk.dir = dir;
        trend_trk.ms = s->now_ms;
        trend_trk.primed = 1u;
    }
    uint32_t tage = s->now_ms - trend_trk.ms;
    int shown_dir = tage < SP_DELAY_MS ? trend_trk.prev : dir;
    draw_arrow(c, 52, 13, shown_dir);
    if (tage < SP_DELAY_MS) {
        kso_draw_text_centered(c, 32, 31, trend_word(trend_trk.prev), true);
    } else if (tage < SP_DELAY_MS + SP_FADE_MS) {
        int p = ease_out((int)((tage - SP_DELAY_MS) * 256u / SP_FADE_MS));
        draw_text_fade_centered(c, 32, 31, trend_word(dir), (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 31, trend_word(dir), true);
    }
    kso_hline(c, 2, 40, 60, true);

    /* buffer fill: one pip per slot, solid while filled; the newest pip
     * grows on an ease-out over 200 ms after each rollover */
    char buf[8];
    buf[0] = (char)('0' + (fill / 10u) % 10u);
    buf[1] = (char)('0' + fill % 10u);
    buf[2] = '/';
    buf[3] = (char)('0' + (HIST / 10) % 10);
    buf[4] = (char)('0' + HIST % 10);
    buf[5] = 0;
    kso_draw_text(c, 3, 44, "BUFFER", true);
    kso_draw_text(c, 61 - kso_text_width(buf), 44, buf, true);
    uint32_t sph = s->now_ms % 1000u;
    for (int i = 0; i < HIST; i++) {
        if (i < (int)fill) {
            if (i == (int)fill - 1 && sph < SP_SEG_MS) {
                int p = ease_out((int)(sph * 256u / SP_SEG_MS));
                int hh = (4 * p) / 256;
                if (hh < 1) hh = 1;
                kso_fill_rect(c, 2 + i * 2, 58 - hh, 2, hh, true);
            } else {
                kso_fill_rect(c, 2 + i * 2, 54, 2, 4, true);
            }
        } else {
            kso_px(c, 2 + i * 2, 55, true);
        }
    }
    kso_hline(c, 2, 66, 60, true);

    /* countdown to the next sample, in whole tenths */
    char tenths[6];
    int len = fmt_num(tenths, (int)((1000u - s->now_ms % 1000u) / 100u));
    tenths[len] = 'S';
    tenths[len + 1] = 0;
    kso_draw_text(c, 3, 70, "NEXT", true);
    kso_draw_text(c, 61 - kso_text_width(tenths), 70, tenths, true);

    /* bar creeps across the current second (continuous loop: linear) */
    kso_rect(c, 2, 82, 60, 7, true);
    kso_fill_rect(c, 3, 83, (int)((s->now_ms % 1000u) * 56u / 1000u), 5, true);
    kso_draw_text_centered(c, 32, 100, "30S WINDOW", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    sample_once(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
