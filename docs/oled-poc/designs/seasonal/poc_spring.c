// Animation: balanced
/*
 * PoC 35 — "Blooming Flower" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttles when idle. The bloom stage is
 * a pure function of the session press total (left+right presses), the drift
 * of the falling petals a pure function of now_ms, so every frame depends only
 * on the state snapshot. WPM only changes how fast the petals fall.
 *
 * Left:  a flower whose petals open as keypresses add up (tight bud at 0
 *        presses, fully open at 96+), stem, two leaves, grass, bloom percent.
 * Right: petals falling on a sine drift over a waving grass line, WPM readout.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the bloom — press progress runs through ease_out (early presses
 *            open the flower quickly, later ones settle), and each fresh
 *            keypress adds a pulse: 100 ms contraction (anticipation),
 *            200 ms ease_out pop, 200 ms ease_in_out settle (follow-through).
 *   SUPPORT: sun rays breathe on a 2000 ms eased Bayer-dithered cycle
 *            (replaces the binary 700 ms blink); pollen motes fade at the
 *            screen edges on a dither instead of popping at the wrap.
 *   TEXTURE: right-half petals fall on an ease_in gravity curve with sine
 *            sway and Bayer edge fades; the grass line waves on a slow sine.
 *   Anchor:  stem, leaves, ground, BLOOM percent and WPM readout hold still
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

#define BLOOM_MAX 96
#define PETALS 8
#define DRIFT_PETALS 10

/* Bloom stage 0..BLOOM_MAX from total keypresses. */
static int bloom_of(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    if (total > (uint32_t)BLOOM_MAX) total = (uint32_t)BLOOM_MAX;
    return (int)total;
}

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

/* Filled triangle, scanline; edges with dy==0 never divide. */
static void fill_tri(kso_canvas_t *c, int ax, int ay, int bx, int by,
                     int cx, int cy, bool on) {
    int ymin = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    int ymax = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    for (int y = ymin; y <= ymax; y++) {
        int xs[3];
        int n = 0;
        if ((y >= ay && y < by) || (y >= by && y < ay))
            xs[n++] = ax + (bx - ax) * (y - ay) / (by - ay);
        if ((y >= by && y < cy) || (y >= cy && y < by))
            xs[n++] = bx + (cx - bx) * (y - by) / (cy - by);
        if ((y >= cy && y < ay) || (y >= ay && y < cy))
            xs[n++] = cx + (ax - cx) * (y - cy) / (ay - cy);
        if (n >= 2) {
            int x0 = xs[0] < xs[1] ? xs[0] : xs[1];
            int x1 = xs[0] < xs[1] ? xs[1] : xs[0];
            kso_hline(c, x0, y, x1 - x0 + 1, on);
        }
    }
}

/* Petal: a line of growing/shrinking discs along direction phase p. */
static void petal(kso_canvas_t *c, int cx, int cy, uint32_t p, int len) {
    int dx = kso_sin32(p + 8u);            /* cos */
    int dy = kso_sin32(p);                 /* sin, negative = up */
    for (int k = 1; k <= len; k++) {
        int x = cx + (dx * k) / 127;
        int y = cy + (dy * k) / 127;
        int w = k < len - k ? k : len - k; /* widest mid-petal */
        if (w > 3) w = 3;
        if (w < 1) w = 1;
        kso_fill_circle(c, x, y, w, true);
    }
}

/* Keypress pulse in [-1, 1]: 100 ms ease_out contraction (anticipation),
 * 200 ms ease_out pop, 200 ms ease_in_out settle (follow-through). */
static int press_pulse(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age < 100u) return -(ease_out((int)(age * 256u / 100u))) / 256;
    if (age < 300u)
        return -1 + (ease_out((int)((age - 100u) * 256u / 200u)) * 2) / 256;
    if (age < 500u)
        return 1 - ease_in_out((int)((age - 300u) * 256u / 200u)) / 256;
    return 0;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int bloom = bloom_of(s);
    /* press progress eased: early presses open fast, later ones settle */
    int be = (ease_out(bloom * 256 / BLOOM_MAX) * BLOOM_MAX) / 256;
    int pulse = press_pulse(s);
    int cx = 30, cy = 58;

    kso_draw_text_centered(c, 32, 2, "SPRING", true);

    /* sun with rays breathing on a 2000 ms eased dithered cycle */
    kso_fill_circle(c, 54, 12, 3, true);
    uint32_t mp = s->now_ms % 2000u;
    int rlevel = mp < 1000u
        ? 4 + (ease_out((int)(mp * 256u / 1000u)) * 8) / 256
        : 12 - (ease_in((int)((mp - 1000u) * 256u / 1000u)) * 8) / 256;
    for (int a = 0; a < 8; a++) {
        int dx = (kso_sin32((uint32_t)a * 4u) * 6) / 127;
        int dy = (kso_sin32((uint32_t)a * 4u + 8u) * 6) / 127;
        dpx(c, 54 + dx, 12 + dy, rlevel);
    }

    /* drifting pollen motes with Bayer-dithered edge fades */
    for (int i = 0; i < 5; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 4242u;
        int px = (int)((s->now_ms / 100u + (n & 0x3Fu)) % 64u);
        int py = 16 + (int)((n >> 6) % 24u) +
                 (kso_sin32(s->now_ms / 400u + (uint32_t)i * 13u) * 2) / 127;
        int level = 16;
        if (px < 6) level = px * 16 / 6;
        else if (px > 57) level = (64 - px) * 16 / 7;
        dpx(c, px, py, level);
    }

    /* petals: closed bud points up, full bloom spreads radially; the
     * keypress pulse contracts and pops the whole flower */
    for (int i = 0; i < PETALS; i++) {
        int p = 24 + ((2 * i - 7) * be) / 48 + pulse;
        int len = 4 + (be * 12) / BLOOM_MAX + pulse;
        if (len < 2) len = 2;
        petal(c, cx, cy, (uint32_t)p, len);
    }
    kso_fill_circle(c, cx, cy, 2 + be / 32 + (pulse > 0 ? 1 : 0), true);

    /* stem, leaves, ground, grass (static anchor) */
    kso_vline(c, cx, cy + 3, 110 - (cy + 3), true);
    fill_tri(c, cx, 92, cx - 9, 88, cx - 9, 95, true);
    fill_tri(c, cx, 101, cx + 9, 97, cx + 9, 104, true);
    kso_hline(c, 0, 110, 64, true);
    for (int x = 2; x < 64; x += 6) kso_vline(c, x, 107, 3, true);

    /* bloom progress from presses (honest telemetry: raw count) */
    kso_draw_text(c, 2, 118, "BLOOM", true);
    draw_u32(c, 34, 118, (uint32_t)((bloom * 100) / BLOOM_MAX));
    kso_draw_text(c, 54, 118, "%", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 2, "WPM", true);
    draw_u32(c, 26, 2, s->wpm);

    /* falling petals on an ease_in gravity curve with sine sway and
     * Bayer-dithered fades at both wrap edges */
    for (int i = 0; i < DRIFT_PETALS; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 12345u;
        int x0 = 4 + (int)((n >> 11) % 56u);
        uint32_t dur = 4000u + (uint32_t)(i % 4) * 1000u -
                       (uint32_t)(s->wpm / 10u) * 100u;
        if (dur < 2000u) dur = 2000u;
        uint32_t ph = (s->now_ms + (n & 0x7Fu) * 13u) % dur;
        int prog = ease_in((int)(ph * 256u / dur));
        int y = -4 + (prog * 124) / 256;                  /* -4..120 */
        int sway = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 7u) * 3) / 127;
        int level = 16;
        if (y < 6) level = (y + 4) * 16 / 10;
        else if (y > 110) level = (120 - y) * 16 / 10;
        if (level > 16) level = 16;
        if (level < 0) level = 0;
        int px = x0 + sway;
        dpx(c, px, y, level);
        dpx(c, px - 1, y, level);
        dpx(c, px + 1, y, level);
        dpx(c, px, y - 1, level);
        dpx(c, px, y + 1, level);
    }

    /* waving grass line (ambient texture) */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int g = 116 + (kso_sin32(s->now_ms / 400u + (uint32_t)x * 3u) * 2) / 127;
        kso_px(c, x, g, true);
    }
    kso_hline(c, 0, 120, 64, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
