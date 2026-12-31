// Animation: balanced
/*
 * PoC — "Heart Monitor" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. Every frame is a
 * pure function of the state and now_ms — no persistent simulation state, so
 * identical inputs always render identical frames.
 *
 * Typing is the pulse: BPM = 45 + wpm (capped at 180) sets the beat period,
 * and PQRST amplitude scales with activity (wpm + press recency), so an idle
 * board shows a near-flat resting strip while typing shows hard QRS spikes.
 * The strip scrolls right to left at 25 ms per pixel: column x samples the
 * beat phase of (x + now_ms/25) * 25.
 *
 * Left:  dotted grid paper, scrolling PQRST strip, 3x BPM digits and a small
 *        heart icon that pops to 2x scale on each beat.
 * Right: taller strip with an event spike on fresh key presses, WPM bar
 *        meter, total keypress counter and a layer tag.
 */
#include "oled_canvas.h"

/* Heart rate: resting 45 BPM plus typing speed, capped like a stress test. */
static uint32_t bpm_of(const kso_state_t *s) {
    uint32_t bpm = 45u + (uint32_t)s->wpm;
    return bpm > 180u ? 180u : bpm;
}
static uint32_t period_of(const kso_state_t *s) {
    return 60000u / bpm_of(s);              /* ms per beat: 333..1333 */
}
/* Activity 0..8 from typing speed and key press recency. */
static int activity_of(const kso_state_t *s) {
    int a = (int)s->wpm / 14;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2400u) a += (int)((2400u - since) / 480u);
    }
    if (a > 8) a = 8;
    return a;
}

/* Triangular bump: amp falls linearly to zero half_w away from center. */
static int bump(uint32_t p, uint32_t center, uint32_t half_w, int amp) {
    uint32_t d = (p >= center) ? (p - center) : (center - p);
    if (d >= half_w) return 0;
    return amp * (int)(half_w - d) / (int)half_w;
}
/* PQRST deflection for beat phase p, normalized so the R peak is 100. */
static int ecg_value(uint32_t p, uint32_t period) {
    uint32_t r = period / 5u;                     /* R peak at 20% of the beat */
    int v = bump(p, period / 11u, 45u, 16);       /* P wave */
    v += bump(p, r - period / 40u, 15u, -12);     /* Q notch */
    v += bump(p, r, 26u, 100);                    /* R spike */
    v += bump(p, r + period / 46u, 20u, -24);     /* S dip */
    v += bump(p, period * 2u / 5u, 70u, 30);      /* T wave */
    return v;
}

/* Strongest deflection inside one 25 ms pixel cell (3 sub-samples). */
static int ecg_cell(uint32_t p, uint32_t period) {
    int best = 0, best_abs = 0;
    for (int i = 0; i < 3; i++) {
        uint32_t q = p + (uint32_t)i * 9u;
        if (q >= period) q -= period;
        int v = ecg_value(q, period);
        int a = (v < 0) ? -v : v;
        if (a > best_abs) { best = v; best_abs = a; }
    }
    return best;
}

/* Scrolling strip: column x plots the beat phase of (x + now_ms/25) * 25. */
static void draw_trace(kso_canvas_t *c, const kso_state_t *s, int y_mid, int amp_max) {
    int amp = amp_max * activity_of(s) / 8;
    if (amp < 1) amp = 1;                   /* idle: near-flat resting line */
    uint32_t period = period_of(s);
    uint32_t p = (((s->now_ms / 25u) % period) * 25u) % period;
    int prev = y_mid;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = y_mid - ecg_cell(p, period) * amp / 100;
        if (x == 0) kso_px(c, x, y, true);
        else kso_line(c, x - 1, prev, x, y, true);
        prev = y;
        p += 25u;
        if (p >= period) p -= period;
    }
}
/* 9x8 pixel heart, row-major MSB-first, 2-byte stride. */
static const uint8_t HEART[16] = {
    0x63, 0x00, /* .##...##. */
    0xFF, 0x80, /* ######### */
    0xFF, 0x80, /* ######### */
    0xFF, 0x80, /* ######### */
    0x7F, 0x00, /* .#######. */
    0x3E, 0x00, /* ..#####.. */
    0x1C, 0x00, /* ...###... */
    0x08, 0x00, /* ....#.... */
};
/* Heart icon anchored to its top-right corner, scaled by whole pixels. */
static void draw_heart(kso_canvas_t *c, int right_x, int top_y, int sc, bool on) {
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 9; col++) {
            if (HEART[row * 2 + (col >> 3)] & (uint8_t)(0x80u >> (col & 7))) {
                kso_fill_rect(c, right_x - (9 - col) * sc, top_y + row * sc, sc, sc, on);
            }
        }
    }
}
/* Scale the 5x7 font up by sc (used for the big BPM readout). */
static void draw_text_scaled(kso_canvas_t *c, int x, int y, int sc, const char *t, bool on) {
    for (; *t; t++, x += 6 * sc) {
        unsigned char u = (unsigned char)*t;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * sc, y + row * sc, sc, sc, on);
                }
            }
        }
    }
}
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char b[10];
    int n = 0;
    if (v == 0u) { kso_draw_char(c, x, y, '0', true); return; }
    while (v > 0u && n < 10) { b[n++] = (char)('0' + (v % 10u)); v /= 10u; }
    for (int j = n - 1; j >= 0; j--) { kso_draw_char(c, x, y, b[j], true); x += 6; }
}
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* grid paper: one dot every 8 px */
    for (int y = 4; y < 124; y += 8) {
        for (int x = 4; x < 64; x += 8) kso_px(c, x, y, true);
    }

    draw_trace(c, s, 30, 22);

    /* heart pops to 2x while the current beat's R peak passes "now" */
    uint32_t period = period_of(s);
    uint32_t phase = (((s->now_ms / 25u) % period) * 25u) % period;
    uint32_t r_peak = period / 5u;
    int scale = (phase + 10u >= r_peak && phase <= r_peak + 90u) ? 2 : 1;
    draw_heart(c, 64, 44, scale, true);

    kso_draw_text(c, 2, 44, "BPM", true);

    /* big BPM digits */
    uint32_t bpm = bpm_of(s);
    char d[4];
    int n = 0;
    if (bpm >= 100u) d[n++] = (char)('0' + (bpm / 100u) % 10u);
    d[n++] = (char)('0' + (bpm / 10u) % 10u);
    d[n++] = (char)('0' + bpm % 10u);
    d[n] = '\0';
    draw_text_scaled(c, 32 - (3 * (6 * n - 1)) / 2, 64, 3, d, true);

    int act = activity_of(s);
    kso_draw_text_centered(c, 32, 92,
        act >= 6 ? "TYPING" : (act >= 1 ? "ACTIVE" : "RESTING"), true);
    kso_draw_text_centered(c, 32, 118, "ECG", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_trace(c, s, 44, 34);

    /* fresh key press (< 200 ms): extra event spike on the leading edge */
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
        s->now_ms - s->last_press_ms < 200u) {
        kso_vline(c, 62, 6, 46, true);
        kso_fill_rect(c, 60, 3, 5, 3, true);
    }

    kso_hline(c, 2, 60, 60, true);

    /* WPM bar meter */
    kso_draw_text(c, 2, 66, "WPM", true);
    kso_rect(c, 20, 66, 42, 8, true);
    uint32_t w = (s->wpm > 140u) ? 140u : s->wpm;
    if (w > 0u) kso_fill_rect(c, 21, 67, (int)(w * 40u / 140u), 6, true);

    /* total keypress counter */
    kso_draw_text(c, 2, 82, "KEYS", true);
    draw_u32(c, 28, 82, s->left_presses + s->right_presses);

    /* layer tag */
    char tag[7];
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    while (i < 6 && lname[i] != '\0') { tag[i] = lname[i]; i++; }
    tag[i] = '\0';
    kso_round_rect(c, 12, 96, 40, 14, 4, true);
    kso_draw_text_centered(c, 32, 99, tag, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
