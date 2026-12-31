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
 */
#include "oled_canvas.h"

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
    int ncandle = (int)(total_of(s) % 10u);

    /* plate + two layers */
    kso_hline(c, 10, 104, 44, true);
    kso_rect(c, 16, 88, 32, 16, true);
    kso_rect(c, 22, 74, 20, 14, true);
    /* icing lines + drips */
    kso_hline(c, 16, 87, 32, true);
    kso_hline(c, 22, 73, 20, true);
    for (int x = 18; x < 48; x += 6) kso_vline(c, x, 88, 1 + x % 3, true);
    for (int x = 24; x < 42; x += 6) kso_vline(c, x, 74, 2, true);

    /* candles with hash-flickering flames */
    for (int i = 0; i < ncandle; i++) {
        int cx = ncandle == 1 ? 32 : 25 + i * 14 / (ncandle - 1);  /* ncandle-1 >= 1 */
        kso_vline(c, cx, 68, 5, true);                /* candle body */
        uint32_t h = hash32(t / 90u + (uint32_t)i * 7u + 1u);
        int fh = 1 + (int)(h % 3u);                   /* flame height 1..3 */
        int fo = (int)((h >> 8) & 1u);                /* sideways flicker */
        kso_px(c, cx, 67, true);
        if (fh >= 2) kso_px(c, cx + fo, 66, true);
        if (fh >= 3) kso_px(c, cx, 65, true);
    }

    /* confetti drifting down above the cake */
    for (uint32_t i = 0; i < 12u; i++) {
        uint32_t h = hash32(i * 19u + 7u);
        uint32_t spd = 50u + (h & 31u);               /* never 0 */
        int y = 8 + (int)(((h >> 8) % 60u + t / spd) % 60u);
        int x = 4 + (int)(h % 56u) + kso_sin32(t / 400u + (h >> 6)) / 64;
        kso_px(c, x, y, true);
        if ((h >> 13) & 1u) kso_px(c, x + 1, y, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = total_of(s);

    /* 83px wide, scrolls across the full 64px clip */
    kso_draw_marquee_centered(c, 0, 64, 8, "HAPPY BIRTHDAY", t, true);
    kso_draw_text_centered(c, 32, 26, "PRESSES", true);
    draw_big3(c, 32, 38, total > 999u ? 999u : total);

    /* three balloons on wavy strings */
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t h = hash32(i * 5u + 2u);
        int bx = 16 + (int)i * 16 + kso_sin32(t / 600u + i * 9u) * 3 / 127;
        int by = 86 + (int)(h % 5u) + kso_sin32(t / 450u + i * 5u) * 3 / 127;
        kso_fill_circle(c, bx, by, 6, true);
        kso_px(c, bx - 2, by - 2, false);            /* shine */
        for (int k = 0; k < 12; k++) {
            int sx = bx + kso_sin32(t / 300u + (uint32_t)k + i * 4u) / 100;
            kso_px(c, sx, by + 6 + k, true);
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
