// Animation: balanced
/*
 * PoC 30 — "Session Clock" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced-cadence session instrument: the clock ticks continuously, so the
 * panel redraws a few times per second. Pure function of now_ms + state plus
 * small change clocks for the eased beats — the same now_ms renders the
 * identical frame. The breathing colon, the KPM sparkline phase and the scan
 * dashes advance with now_ms; wpm only scales the sparkline amplitude
 * (intensity, never layout) and typing recency comes from last_press_ms.
 *
 * Left:  big mm:ss session clock since power-on (colon breathes through a
 *        Bayer fade) and a 32-column KPM sparkline, plus last key and an
 *        "AGO x.xS" recency readout.
 * Right: layer pill, total / L / R key counters with mini split bars, big
 *        WPM digits, a moving scan-dash line and the same AGO readout with a
 *        breathing dot.
 *
 * Motion: ease-out family for every discrete beat; linear phase is reserved
 *         for the continuous loops (sparkline wave, scan dashes) per spec.
 *         Hero:    the mini split bars — on each press they take a 100 ms
 *                  anticipation retract, then ease to the new share over
 *                  300 ms.
 *         Support: the clock colon and the recency dot breathe through Bayer
 *                  ramps (200 ms ramps on a 1000 ms period) instead of binary
 *                  blinks; the big WPM digits dip 1 px for 100 ms
 *                  (anticipation) then slide up 2 px over 200 ms; the layer
 *                  pill Bayer-refreshes over 200 ms starting 100 ms after a
 *                  layer change (follow-through).
 *         Texture: the sparkline wave and scan dashes (slow loops).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define UP_BAR_MS   300u
#define UP_WPM_MS   200u
#define UP_FADE_MS  200u
#define UP_DELAY_MS 100u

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

/* Generic eased value track: 100 ms anticipation counter-move, then an
 * ease-out approach to the target over dur_ms. */
typedef struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} ease_track_t;

static int ease_track(ease_track_t *tr, int target, uint32_t now_ms, uint32_t dur_ms) {
    if (tr->primed == 0u || tr->target != target) {
        tr->from = tr->primed ? tr->shown : target;
        tr->target = target;
        tr->ms = now_ms;
        tr->primed = 1u;
    }
    uint32_t age = now_ms - tr->ms;
    int dir = (target > tr->from) ? 1 : (target < tr->from ? -1 : 0);
    int start = tr->from - dir;
    int shown;
    if (age < 100u) {
        shown = start;
    } else {
        uint32_t t = age - 100u;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

/* Saturate press counters so products like v*100 stay inside int32. */
static uint32_t cap_p(uint32_t v) {
    return v > 99999u ? 99999u : v;
}

static int u32_into(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) { buf[0] = '0'; return 1; }
    while (v > 0u) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    for (int k = 0; k < n; k++) buf[k] = tmp[n - 1 - k];
    return n;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = u32_into(buf, v);
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static int big_width(const char *t, int scale) {
    int n = 0;
    while (t[n]) n++;
    return n > 0 ? n * 6 * scale - scale : 0;
}

static void draw_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void draw_big(kso_canvas_t *c, int x, int y, const char *t, int scale, bool on) {
    for (; *t; t++, x += 6 * scale) draw_big_char(c, x, y, *t, scale, on);
}

/* Breathe level: 200 ms Bayer ramps on a 1000 ms period. */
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

/* mm:ss since boot at 2x, minutes wrap at 100, colon breathes via Bayer. */
static void draw_clock(kso_canvas_t *c, int cx, int y, uint32_t now_ms) {
    uint32_t total = now_ms / 1000u;
    uint32_t mm = total / 60u;
    uint32_t ss = total % 60u;
    if (mm > 99u) mm = 99u;
    char buf[6];
    buf[0] = (char)('0' + (mm / 10u) % 10u);
    buf[1] = (char)('0' + mm % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (ss / 10u) % 10u);
    buf[4] = (char)('0' + ss % 10u);
    buf[5] = '\0';
    int x = cx - big_width(buf, 2) / 2;
    int x0 = x;
    for (int i = 0; buf[i]; i++, x += 12) {
        draw_big_char(c, x, y, buf[i], 2, true);
    }
    colon_punch(c, x0 + 2 * 12, y, 2, breathe_level(now_ms));
}

/* 32-column KPM sparkline; wpm scales the amplitude only, never the layout.
 * Continuous wave loop: linear phase, quantized to 200 ms per the spec. */
static void sparkline(kso_canvas_t *c, uint32_t now_ms, uint8_t wpm) {
    int amp = 4 + (int)wpm / 10;                /* 4..29 */
    kso_hline(c, 2, 78, 60, true);
    for (int i = 0; i < 32; i++) {
        int x = 2 + i * 2;
        int v = 18 + (kso_sin32(now_ms / 200u + (uint32_t)i * 5u) * amp) / 127;
        if (v < 2) v = 2;
        if (v > 34) v = 34;
        kso_vline(c, x, 78 - v, v, true);
    }
}

/* "AGO x.xS" from last_press_ms (wrap-safe; "--" when unknown/stale). */
static void draw_ago(kso_canvas_t *c, int x, int y, const kso_state_t *s) {
    char buf[10];
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        buf[0] = 'A'; buf[1] = 'G'; buf[2] = 'O'; buf[3] = ' ';
        buf[4] = (char)('0' + (since / 1000u) % 10u);
        buf[5] = '.';
        buf[6] = (char)('0' + (since / 100u) % 10u);
        buf[7] = 'S';
        buf[8] = '\0';
    } else {
        buf[0] = 'A'; buf[1] = 'G'; buf[2] = 'O'; buf[3] = ' ';
        buf[4] = '-'; buf[5] = '-'; buf[6] = '\0';
    }
    kso_draw_text(c, x, y, buf, true);
}

/* Short moving dash line — a scan marker that proves the panel is alive.
 * Continuous loop: linear phase, quantized to 100 ms. */
static void scan_dashes(kso_canvas_t *c, int y, uint32_t now_ms) {
    for (int k = 0; k < 7; k++) {
        int x = (int)((now_ms / 100u + (uint32_t)k * 9u) % 64u);
        kso_px(c, x, y, true);
        kso_px(c, x, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "SESSION", true);
    draw_clock(c, 32, 12, s->now_ms);
    kso_hline(c, 2, 34, 60, true);

    sparkline(c, s->now_ms, s->wpm);
    kso_draw_text(c, 2, 84, "KPM", true);
    draw_u32(c, 40, 84, (uint32_t)s->wpm * 5u);

    kso_hline(c, 2, 94, 60, true);
    kso_draw_text(c, 2, 100, "KEY", true);
    if (s->last_key[0]) {
        char kb[11];
        int k = 0;
        while (s->last_key[k] && k < 10) { kb[k] = s->last_key[k]; k++; }
        kb[k] = '\0';
        kso_draw_text(c, 26, 100, kb, true);
    } else {
        kso_draw_text(c, 26, 100, "-", true);
    }
    draw_ago(c, 2, 114, s);
}

/* WPM-change clock for the anticipation dip + slide. */
static struct {
    uint32_t wpm;
    uint32_t ms;
    uint8_t primed;
} wpm_trk;

/* Layer-change clock for the pill Bayer refresh. */
static struct {
    uint8_t layer;
    uint32_t ms;
    uint8_t primed;
} lay_trk;

static ease_track_t bar_l_trk;
static ease_track_t bar_r_trk;

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STATS", true);
    scan_dashes(c, 10, s->now_ms);

    /* layer pill: Bayer-refreshes over 200 ms starting 100 ms after a layer
     * change (follow-through) */
    if (lay_trk.primed == 0u || lay_trk.layer != s->layer) {
        lay_trk.layer = s->layer;
        lay_trk.ms = s->now_ms;
        lay_trk.primed = 1u;
    }
    uint32_t lage = s->now_ms - lay_trk.ms;
    int pill_level = 16;
    if (lage >= UP_DELAY_MS && lage < UP_DELAY_MS + UP_FADE_MS) {
        pill_level = (int)((lage - UP_DELAY_MS) * 16u / UP_FADE_MS);
    } else if (lage < UP_DELAY_MS) {
        pill_level = 16;
    }
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    char lb[10];
    int k = 0;
    while (nm[k] && k < 9) { lb[k] = nm[k]; k++; }
    lb[k] = '\0';
    for (int j = 0; j < 14; j++) {
        for (int i = 0; i < 60; i++) {
            if (fade_hit(2 + i, 16 + j, pill_level)) kso_px(c, 2 + i, 16 + j, true);
        }
    }
    kso_draw_text_centered(c, 32, 19, lb, pill_level < 8);

    kso_hline(c, 2, 36, 60, true);

    uint32_t l = cap_p(s->left_presses);
    uint32_t r = cap_p(s->right_presses);
    uint32_t total = l + r;

    kso_draw_text(c, 2, 44, "KEYS", true);
    draw_u32(c, 30, 44, total);

    kso_draw_text(c, 2, 58, "L", true);
    draw_u32(c, 12, 58, l);
    kso_draw_text(c, 2, 72, "R", true);
    draw_u32(c, 12, 72, r);

    /* mini split bars next to the L/R counters: hero eased tracks with a
     * 100 ms anticipation retract built in */
    kso_rect(c, 28, 59, 34, 6, true);
    kso_rect(c, 28, 73, 34, 6, true);
    if (total > 0u) {
        int fl_target = (int)((l * 32u) / total);
        int fr_target = (int)((r * 32u) / total);
        if (fl_target > 32) fl_target = 32;
        if (fr_target > 32) fr_target = 32;
        int fl = ease_track(&bar_l_trk, fl_target, s->now_ms, UP_BAR_MS);
        int fr = ease_track(&bar_r_trk, fr_target, s->now_ms, UP_BAR_MS);
        if (fl > 32) fl = 32;
        if (fr > 32) fr = 32;
        if (fl > 0) kso_fill_rect(c, 29, 60, fl, 4, true);
        if (fr > 0) kso_fill_rect(c, 29, 74, fr, 4, true);
    }

    kso_hline(c, 2, 86, 60, true);
    kso_draw_text(c, 2, 94, "WPM", true);

    /* Big WPM digits: 100 ms dip (anticipation), then slide up 2 px into
     * place over 200 ms on each change. */
    if (wpm_trk.primed == 0u || wpm_trk.wpm != s->wpm) {
        wpm_trk.wpm = s->wpm;
        wpm_trk.ms = s->now_ms;
        wpm_trk.primed = 1u;
    }
    uint32_t wage = s->now_ms - wpm_trk.ms;
    int dy = 0;
    if (wage < UP_DELAY_MS) dy = 1;
    else if (wage < UP_DELAY_MS + UP_WPM_MS) {
        int p = ease_out((int)((wage - UP_DELAY_MS) * 256u / UP_WPM_MS));
        dy = ((256 - p) * 2) / 256;
    }
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    draw_big(c, 32 - big_width(n, 2) / 2, 102 + dy, n, 2, true);

    /* breathing dot + recency readout (Bayer ramp instead of binary blink) */
    int level = breathe_level(s->now_ms);
    for (int j = 0; j < 7; j++) {
        for (int i = 0; i < 4; i++) {
            if (fade_hit(2 + i, 118 + j, level)) kso_px(c, 2 + i, 118 + j, true);
        }
    }
    draw_ago(c, 12, 118, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
