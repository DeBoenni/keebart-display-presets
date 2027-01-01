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
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the heartbeat, fixed 900 ms period shaped as four beats:
 *            100 ms ease_in_out anticipation dip (100->94%), 300 ms
 *            ease_out expansion (94->142%), 300 ms ease_in_out settle
 *            (142->100%, follow-through), 200 ms hold (rest discipline).
 *            Replaces the old symmetric sine-squared pulse.
 *   SUPPORT: the two ECG leads scroll as continuous loops with a 100 ms
 *            stagger between them; each trace fades out along its tail on
 *            an ease_in Bayer dither instead of a hard clip at the edge.
 *   Anchor:  XOXO tag, ECG/BPM labels and the big BPM digits hold still
 *            (telemetry restraint).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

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

/* Eased heartbeat scale percent over the fixed 900 ms period:
 * anticipation dip, ease_out expansion, ease_in_out settle, hold. */
static int beat_scale(uint32_t t) {
    uint32_t ph = t % 900u;
    if (ph < 100u)
        return 100 - (ease_in_out((int)(ph * 256u / 100u)) * 6) / 256;
    if (ph < 400u)
        return 94 + (ease_out((int)((ph - 100u) * 256u / 300u)) * 48) / 256;
    if (ph < 700u)
        return 142 - (ease_in_out((int)((ph - 400u) * 256u / 300u)) * 42) / 256;
    return 100;
}

/* One heartbeat: filled heart scaled by the eased beat curve. */
static void heart_beat(kso_canvas_t *c, uint32_t t) {
    int scale = beat_scale(t);                     /* 94..142 */
    int cx = 32, cy = 44;
    int r = 11 * scale / 100;                      /* 10..15 */
    int drop = 20 * scale / 100;                   /* 18..28, never 0 */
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

/* Scrolling trace; vertical runs keep the line continuous. The tail
 * (x >= 44) fades out on an ease_in Bayer dither instead of clipping. */
static void ecg_line(kso_canvas_t *c, uint32_t phase, int base) {
    int y0 = base - ECG[phase & 31u];
    for (int x = 1; x < 64; x++) {
        int y1 = base - ECG[(phase + (uint32_t)x) & 31u];
        int lo = y0 < y1 ? y0 : y1;
        int hi = y0 < y1 ? y1 : y0;
        int level = 16;
        if (x >= 44)
            level = 16 - (ease_in((x - 44) * 256 / 20) * 16) / 256;
        for (int y = lo; y <= hi; y++) dpx(c, x, y, level);
        y0 = y1;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    heart_beat(c, s->now_ms);
    kso_draw_text_centered(c, 32, 104, "XOXO", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* two leads, the second staggered 100 ms behind the first */
    uint32_t phase = s->now_ms / 40u;
    kso_draw_text(c, 2, 2, "ECG", true);
    ecg_line(c, phase, 34);
    ecg_line(c, ((s->now_ms + 100u) / 40u) * 3u + 7u, 74);
    uint32_t bpm = 60u + s->wpm;
    kso_draw_text_centered(c, 32, 92, "BPM", true);
    draw_big3(c, 32, 102, bpm > 999u ? 999u : bpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
