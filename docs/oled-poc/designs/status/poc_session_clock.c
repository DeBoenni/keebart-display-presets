// Animation: balanced
/*
 * PoC 313 — "Session Clock" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the clock ticks all the time, so the panel repaints a few
 * times per second while awake. Session time is now_ms from power-on, minutes
 * wrap at 100, and every age is an unsigned difference.
 *
 * Left:  session mm:ss at 2x, session KPM, a twelve-bar per-second KPM chart
 *        with an inverted dotted cursor column, the key total, and a bar
 *        for the position inside the hundred-minute wrap.
 * Right: layer pill, WPM at 3x, LEFT and RIGHT counters, a "SEC : ss" ticker
 *        whose colon breathes through a Bayer fade, and the last key.
 *
 * Motion: ease-out family for every discrete beat; linear phase is reserved
 *         for the continuous cursor sweep (a loop, per spec).
 *         Hero:    the KPM chart — each new second's bar grows upward on an
 *                  ease-out over 200 ms after the rollover instead of
 *                  popping in fully formed.
 *         Support: the WPM digits dip 1 px for 100 ms (anticipation) then
 *                  slide up 2 px into place over 200 ms on each change; the
 *                  hundred-minute bar eases from the previous minute's
 *                  position over 300 ms after each rollover; the SEC colon
 *                  breathes through a Bayer ramp (200 ms ramps, 1000 ms
 *                  period) instead of a binary blink; the KEY line Bayer-
 *                  fades in 100 ms after a key change (follow-through).
 *         Texture: the dotted cursor sweep (continuous loop).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define SC_SLOTS     12
#define SC_CHART_TOP 46
#define SC_CHART_H   30
#define SC_FULL_KPM  600
#define SC_PITCH     5

#define SC_BAR_MS    200u
#define SC_WPM_MS    200u
#define SC_WRAP_MS   300u
#define SC_FADE_MS   200u
#define SC_DELAY_MS  100u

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

static uint8_t sc_bar[SC_SLOTS];   /* newest bar height per second, in px */
static uint32_t sc_second;         /* whole second of the last sample */
static uint32_t sc_total;          /* key total at the last sample */
static bool sc_seeded;

static int clamp_i(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Decimal, zero padded up to `width` digits; returns the length. */
static int fmt_u32(char *buf, uint32_t v, int width) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    while (n < width && n < 10) rev[n++] = '0';
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* Scaled 5x7 text: every font pixel becomes a scale x scale block. */
static void big_text(kso_canvas_t *c, int x, int y, const char *t, int scale, bool on) {
    for (; *t; t++, x += 6 * scale) {
        unsigned char u = (unsigned char)*t;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row))
                    kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void big_centered(kso_canvas_t *c, int cx, int y, const char *t, int scale, bool on) {
    big_text(c, cx - kso_text_width(t) * scale / 2, y, t, scale, on);
}

static void num_right(kso_canvas_t *c, int x_right, int y, uint32_t v) {
    char buf[11];
    int n = fmt_u32(buf, v, 1);
    kso_draw_text(c, x_right - (n * 6 - 1), y, buf, true);
}

/* Session rate in keys per minute; the key count is capped so the multiply
   stays inside 32 bits, and a board under a second old reports one second. */
static int session_kpm(uint32_t total, uint32_t now_ms) {
    uint32_t keys = total > 60000u ? 60000u : total;
    uint32_t ms = now_ms < 1000u ? 1000u : now_ms;
    uint32_t k = keys * 60000u / ms;
    return (int)(k > 999u ? 999u : k);
}

static uint8_t bar_of(int kpm) {
    int h = clamp_i(kpm * SC_CHART_H / SC_FULL_KPM, 0, SC_CHART_H);
    return (uint8_t)(kpm > 0 && h == 0 ? 1 : h);
}

/* One slot per whole second: the row scrolls left and the newest sample lands
   on the right. The first frame of a session fills every slot with a ramp of
   the current rate, so the panel never opens on an empty chart. */
static void chart_update(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t sec = s->now_ms / 1000u;
    if (!sc_seeded) {
        int rate = session_kpm(total, s->now_ms);
        for (int i = 0; i < SC_SLOTS; i++) sc_bar[i] = bar_of(rate * (i + 1) / SC_SLOTS);
        sc_second = sec;
        sc_total = total;
        sc_seeded = true;
        return;
    }
    if (sec == sc_second) return;
    uint32_t steps = sec - sc_second;
    if (steps > (uint32_t)SC_SLOTS) steps = (uint32_t)SC_SLOTS;
    uint32_t keys = total - sc_total;
    if (keys > 60000u) keys = 60000u;
    int kpm = (int)(keys * 60000u / (steps * 1000u));
    for (uint32_t k = 0; k < steps; k++) {
        for (int i = 0; i < SC_SLOTS - 1; i++) sc_bar[i] = sc_bar[i + 1];
        sc_bar[SC_SLOTS - 1] = bar_of(k + 1u == steps ? kpm : 0);
    }
    sc_second = sec;
    sc_total = total;
}

static void chart_draw(kso_canvas_t *c, const kso_state_t *s) {
    int base = SC_CHART_TOP + SC_CHART_H;
    kso_hline(c, 2, base, 60, true);
    /* Hero: the newest bar grows upward on an ease-out over 200 ms after
     * each second rollover instead of popping in fully formed. */
    uint32_t sph = s->now_ms % 1000u;
    int grow = 256;
    if (sph < SC_BAR_MS) grow = ease_out((int)(sph * 256u / SC_BAR_MS));
    for (int i = 0; i < SC_SLOTS; i++) {
        int h = sc_bar[i];
        if (h > SC_CHART_H) h = SC_CHART_H;
        if (i == SC_SLOTS - 1 && grow < 256) h = (h * grow) / 256;
        if (h > 0) kso_fill_rect(c, 3 + i * SC_PITCH, base - h, 4, h, true);
    }
    /* Cursor: one column per 100 ms, dotted and inverted, so it reads as a
       head over the bars and over the empty rows above them (loop: linear). */
    int cx = 4 + (int)((s->now_ms / 100u) % (uint32_t)SC_SLOTS) * SC_PITCH;
    for (int y = SC_CHART_TOP; y <= base; y += 2) kso_px(c, cx, y, !kso_get_px(c, cx, y));
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    int base = SC_CHART_TOP + SC_CHART_H;
    char buf[8];
    chart_update(s);
    kso_draw_text_centered(c, 32, 1, "SESSION", true);
    /* minutes wrap at 100, so the clock never needs a third minute digit */
    uint32_t sec = (s->now_ms / 1000u) % 6000u;
    fmt_u32(buf, sec / 60u, 2);
    buf[2] = ':';
    fmt_u32(buf + 3, sec % 60u, 2);
    big_centered(c, 32, 12, buf, 2, true);
    for (int x = 3; x < 61; x += 3) kso_px(c, x, 30, true);
    kso_draw_text(c, 3, 35, "KPM", true);
    num_right(c, 60, 35, (uint32_t)session_kpm(total, s->now_ms));
    chart_draw(c, s);
    kso_draw_text_centered(c, 32, base + 3, "PER SEC", true);
    for (int x = 3; x < 61; x += 3) kso_px(c, x, base + 14, true);
    kso_draw_text(c, 3, base + 18, "KEYS", true);
    num_right(c, 60, base + 18, total);
    /* position inside the hundred-minute wrap: eases from the previous
     * minute's position over 300 ms after each rollover (support). */
    int mins = (int)((s->now_ms / 60000u) % 100u);
    int prev_mins = (mins + 99) % 100;
    uint32_t mph = s->now_ms % 60000u;
    int shown_mins = mins;
    if (mph < SC_WRAP_MS) {
        int p = ease_out((int)(mph * 256u / SC_WRAP_MS));
        int delta = (mins - prev_mins + 100) % 100;
        shown_mins = (prev_mins + (delta * p) / 256) % 100;
    }
    kso_rect(c, 3, base + 30, 58, 7, true);
    if (shown_mins > 0) {
        kso_fill_rect(c, 4, base + 31, clamp_i(shown_mins * 56 / 100, 1, 56), 5, true);
    }
}

/* WPM-change clock for the anticipation dip + slide. */
static struct {
    uint32_t wpm;
    uint32_t ms;
    uint8_t primed;
} wpm_trk;

/* Key-change clock for the KEY line follow-through fade. */
static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* Colon breathe level: 200 ms Bayer ramps on a 1000 ms period. */
static int breathe_level(uint32_t now_ms) {
    uint32_t ph = now_ms % 1000u;
    if (ph < 200u) return (int)(ph * 16u / 200u);
    if (ph < 500u) return 16;
    if (ph < 700u) return 16 - (int)((ph - 500u) * 16u / 200u);
    return 0;
}

/* Punch the ':' glyph pixels (font columns 1-2, rows 1,2,4,5) through the
 * Bayer fade so the colon dissolves and re-forms instead of blinking. */
static void colon_punch(kso_canvas_t *c, int x, int y, int scale, int level) {
    static const uint8_t ROWS[4] = { 1u, 2u, 4u, 5u };
    for (int col = 1; col <= 2; col++) {
        for (int r = 0; r < 4; r++) {
            for (int dx = 0; dx < scale; dx++) {
                for (int dy = 0; dy < scale; dy++) {
                    int px = x + col * scale + dx;
                    int py = y + (int)ROWS[r] * scale + dy;
                    if (!fade_hit(px, py, level)) kso_px(c, px, py, false);
                }
            }
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[8];
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_fill_round_rect(c, 2, 2, 60, 13, 4, true);
    kso_draw_marquee_centered(c, 4, 56, 5, lname, s->now_ms, false);
    kso_draw_text_centered(c, 32, 22, "WPM", true);

    /* WPM at 3x: 100 ms dip (anticipation), then slides up 2 px into place
     * over 200 ms on each change. */
    if (wpm_trk.primed == 0u || wpm_trk.wpm != s->wpm) {
        wpm_trk.wpm = s->wpm;
        wpm_trk.ms = s->now_ms;
        wpm_trk.primed = 1u;
    }
    uint32_t wage = s->now_ms - wpm_trk.ms;
    int dy = 0;
    if (wage < SC_DELAY_MS) dy = 1;
    else if (wage < SC_DELAY_MS + SC_WPM_MS) {
        int p = ease_out((int)((wage - SC_DELAY_MS) * 256u / SC_WPM_MS));
        dy = ((256 - p) * 2) / 256;
    }
    fmt_u32(buf, s->wpm, 1);
    big_centered(c, 32, 32 + dy, buf, 3, true);

    kso_draw_text(c, 3, 60, "LEFT", true);
    num_right(c, 60, 60, s->left_presses);
    kso_draw_text(c, 3, 70, "RIGHT", true);
    num_right(c, 60, 70, s->right_presses);

    /* "SEC : ss" ticker. The colon breathes through a Bayer ramp (200 ms
     * ramps on a 1000 ms period) instead of a binary 500 ms blink. */
    for (int x = 3; x < 61; x += 3) kso_px(c, x, 82, true);
    kso_draw_text(c, 6, 88, "SEC", true);
    big_text(c, 26, 85, ":", 2, true);
    colon_punch(c, 26, 85, 2, breathe_level(s->now_ms));
    fmt_u32(buf, (s->now_ms / 1000u) % 60u, 2);
    big_text(c, 38, 85, buf, 2, true);
    for (int x = 3; x < 61; x += 3) kso_px(c, x, 101, true);

    /* KEY line: Bayer-fades in 100 ms after a key change (follow-through). */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    kso_draw_text(c, 3, 110, "KEY", true);
    char key[7];
    int n = 0;
    while (n < 6 && s->last_key[n]) {
        key[n] = s->last_key[n];
        n++;
    }
    key[n] = '\0';
    const char *show = n > 0 ? key : "--";
    if (kage < SC_DELAY_MS && key_trk.prev[0] != '\0') {
        char prev[7];
        int m = 0;
        while (m < 6 && key_trk.prev[m]) { prev[m] = key_trk.prev[m]; m++; }
        prev[m] = '\0';
        kso_draw_text(c, 26, 110, prev, true);
    } else if (kage < SC_DELAY_MS + SC_FADE_MS) {
        int p = ease_out((int)((kage - SC_DELAY_MS) * 256u / SC_FADE_MS));
        draw_text_fade(c, 26, 110, show, (p * 16) / 256);
    } else {
        kso_draw_text(c, 26, 110, show, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
