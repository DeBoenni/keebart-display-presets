// Animation: always
/*
 * PoC 82 — "Valentine" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. Left is one big filled heart (two lobes plus a
 * filled triangle) whose size pulses with a heartbeat derived from
 * now_ms — integer scaling only. Right is a two-lead scrolling ECG: a
 * 32-step P-QRS-T table scrolled by now_ms, plus BPM digits computed from
 * wpm (bpm = 60 + wpm). Distinct from poc_hearts.c, which floats many
 * small hearts; here a single large heart beats on the left.
 *
 * Left:  big beating heart (lobes + triangle, scaled by the beat pulse),
 *        XOXO tag.
 * Right: two scrolling ECG traces with QRS spikes, BPM label, 3x BPM digits.
 *
 * Inspired by TurtleAnimations legacy/arametric_heart.py (the parametric
 * heart curve — here the heart is drawn geometrically and scaled by a beat
 * instead of plotted pointwise).
 */
#include "oled_canvas.h"

static void draw_big3(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

/* One heartbeat: filled heart scaled by a sine pulse, one beat per 900 ms. */
static void heart_beat(kso_canvas_t *c, uint32_t t) {
    uint32_t ph = (t % 900u) * 32u / 900u;
    int v = kso_sin32(ph);
    int pulse = v > 0 ? v * v / 127 : 0;             /* 0..127 */
    int scale = 100 + pulse / 3;                     /* 100..142 */
    int cx = 32, cy = 44;
    int r = 11 * scale / 100;                        /* 11..15 */
    int drop = 20 * scale / 100;                     /* 20..28, never 0 */
    kso_fill_circle(c, cx - r, cy, r, true);
    kso_fill_circle(c, cx + r, cy, r, true);
    for (int j = 0; j < drop; j++) {
        int hw = 2 * r * (drop - j) / drop;
        kso_fill_rect(c, cx - hw, cy + j, 2 * hw + 1, 1, true);
    }
    /* shine on the left lobe */
    kso_px(c, cx - r + 2, cy - r + 2, false);
    kso_px(c, cx - r + 3, cy - r + 1, false);
}

/* 32-step ECG waveform: P wave, QRS spike, T wave (baseline 0). */
static const int8_t ECG[32] = {
     0,  0,  0,  0,  0,  0,  4,  0, -6, 26, -12,  0,  0,  0,  0,  0,
     6,  4,  0,  0,  0,  0,  0,  0,  0,  0,   0,  0,  0,  0,  0,  0
};

/* Scrolling trace; vertical runs keep the line continuous. */
static void ecg_line(kso_canvas_t *c, uint32_t phase, int base) {
    int y0 = base - ECG[phase & 31u];
    for (int x = 1; x < 64; x++) {
        int y1 = base - ECG[(phase + (uint32_t)x) & 31u];
        int lo = y0 < y1 ? y0 : y1;
        int hi = y0 < y1 ? y1 : y0;
        kso_vline(c, x, lo, hi - lo + 1, true);
        y0 = y1;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    heart_beat(c, s->now_ms);
    kso_draw_text_centered(c, 32, 104, "XOXO", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms / 40u;
    kso_draw_text(c, 2, 2, "ECG", true);
    ecg_line(c, phase, 34);
    ecg_line(c, phase * 3u + 7u, 74);
    uint32_t bpm = 60u + s->wpm;
    kso_draw_text_centered(c, 32, 92, "BPM", true);
    draw_big3(c, 32, 102, bpm > 999u ? 999u : bpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
