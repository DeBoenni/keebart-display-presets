// Animation: balanced
/*
 * PoC 84 — "Birthday Cake" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a two-layer cake with dripping icing on a plate.
 * The number of candles is the last decimal digit of total keypresses, and
 * each flame flickers via a hash of now_ms; confetti dots drift down over
 * the cake. Right: a scrolling HAPPY BIRTHDAY marquee, the total press
 * count as big digits, and three balloons swaying on wavy strings.
 *
 * Left:  plate, two cake layers, icing drips, N candles (N = last digit of
 *        total presses) with hash-flickering flames, falling confetti.
 * Right: HAPPY BIRTHDAY marquee, PRESSES big digits, three swaying balloons.
 *
 * Inspired by TurtleAnimations interactive/keyboard_fireworks.py (confetti
 * bursts tied to key events) and legacy/colorburst_sunflower.py (radial
 * burst — here the candles and confetti).
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    candle flames — on a fresh keypress they dip to 1px for 100 ms
 *            (anticipation), then flare upward with ease_out over 400 ms.
 *   SUPPORT: confetti — gravity-eased fall (ease_in) with sine sway arcs and
 *            Bayer-dithered fades at both wrap edges; a dithered sparkle puff
 *            drifts out with ease_in_out and settles 100 ms after the flare
 *            peaks (follow-through).
 *   TEXTURE: balloon sway + marquee — slow continuous loops, 100 ms stagger
 *            between the three balloons (0/100/200 ms, cap 500 ms).
 *   Fades:   4x4 Bayer dither (BAYER4) replaces binary on/off transitions.
 *   Anchor:  the cake, plate and PRESSES digits hold still (restraint).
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

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    return n ^ (n >> 16);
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

static uint32_t total_of(const kso_state_t *s) {
    uint32_t sum = s->left_presses + s->right_presses;
    return sum < s->left_presses ? 0xFFFFFFFFu : sum;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t age = t - s->last_press_ms;
    int ncandle = (int)(total_of(s) % 10u);

    /* plate + two layers (static anchor) */
    kso_hline(c, 10, 104, 44, true);
    kso_rect(c, 16, 88, 32, 16, true);
    kso_rect(c, 22, 74, 20, 14, true);
    /* icing lines + drips */
    kso_hline(c, 16, 87, 32, true);
    kso_hline(c, 22, 73, 20, true);
    for (int x = 18; x < 48; x += 6) kso_vline(c, x, 88, 1 + x % 3, true);
    for (int x = 24; x < 42; x += 6) kso_vline(c, x, 74, 2, true);

    /* candles: hash flicker quantized to 100 ms + keypress flare */
    for (int i = 0; i < ncandle; i++) {
        int cx = ncandle == 1 ? 32 : 25 + i * 14 / (ncandle - 1);  /* ncandle-1 >= 1 */
        kso_vline(c, cx, 68, 5, true);                /* candle body */
        uint32_t h = hash32(t / 100u + (uint32_t)i * 7u + 1u);
        int fh = 1 + (int)(h % 3u);                   /* flame height 1..3 */
        int fo = (int)((h >> 8) & 1u);                /* sideways flicker */
        if (age < 100u) {
            fh = 1;                                   /* anticipation: dip */
        } else if (age < 500u) {
            fh += 1 + ease_out((int)((age - 100u) * 256u / 400u)) / 128;
        }
        if (fh > 5) fh = 5;
        kso_px(c, cx, 67, true);
        if (fh >= 2) kso_px(c, cx + fo, 66, true);
        if (fh >= 3) kso_px(c, cx, 65, true);
        if (fh >= 4) kso_px(c, cx - fo, 64, true);
        if (fh >= 5) kso_px(c, cx, 63, true);
    }

    /* follow-through: dithered sparkle puff drifts out and settles 100 ms
     * after the flare peaks, fading on an ease_in_out curve */
    if (age >= 500u && age < 900u) {
        int p = ease_in_out((int)((age - 500u) * 256u / 400u));
        int level = 16 - (p * 16) / 256;
        for (uint32_t i = 0; i < 6u; i++) {
            uint32_t h = hash32(i * 31u + 5u);
            int dx = (int)(h % 9u) - 4;               /* -4..4 */
            int dy = -2 - (int)((h >> 8) % 6u);       /* upward bias */
            int sx = 32 + ((dx * p) / 256) * 2;
            int sy = 60 + (dy * p) / 256;
            dpx(c, sx, sy, level);
        }
    }

    /* confetti: gravity-eased fall (ease_in), sine sway arc, Bayer fade
     * at both wrap edges so dots dissolve instead of popping */
    for (uint32_t i = 0; i < 12u; i++) {
        uint32_t h = hash32(i * 19u + 7u);
        uint32_t dur = 3000u + (h & 3u) * 1000u;       /* 3000..6000 ms */
        uint32_t ph = (t + (h >> 8) % dur) % dur;
        int prog = ease_in((int)(ph * 256u / dur));
        int y = -4 + (prog * 76) / 256;                /* -4..72 */
        int x = 4 + (int)(h % 56u) + kso_sin32(t / 400u + (h >> 6)) / 64;
        int level = 16;
        if (y < 4) level = (y + 4) * 4;
        else if (y > 60) level = (72 - y) * 2;
        if (level > 16) level = 16;
        dpx(c, x, y, level);
        if ((h >> 13) & 1u) dpx(c, x + 1, y, level);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = total_of(s);

    /* 83px wide, scrolls across the full 64px clip (continuous loop) */
    kso_draw_marquee_centered(c, 0, 64, 8, "HAPPY BIRTHDAY", t, true);
    kso_draw_text_centered(c, 32, 26, "PRESSES", true);
    draw_big3(c, 32, 38, total > 999u ? 999u : total);

    /* three balloons on wavy strings, 100 ms stagger per balloon */
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t h = hash32(i * 5u + 2u);
        uint32_t ts = t + i * 100u;                    /* stagger 0/100/200 ms */
        int bx = 16 + (int)i * 16 + kso_sin32(ts / 600u + i * 9u) * 3 / 127;
        int by = 86 + (int)(h % 5u) + kso_sin32(ts / 500u + i * 5u) * 3 / 127;
        kso_fill_circle(c, bx, by, 6, true);
        kso_px(c, bx - 2, by - 2, false);            /* shine */
        for (int k = 0; k < 12; k++) {
            int sx = bx + kso_sin32(ts / 300u + (uint32_t)k + i * 4u) / 100;
            kso_px(c, sx, by + 6 + k, true);
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
