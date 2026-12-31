// Animation: balanced
/*
 * PoC 93 — "Compass" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a needle rotates slowly with now_ms on a 32-step phase
 * (one full turn in about 2 s); wpm is shown as wind speed. Inspired by
 * TurtleAnimations legacy/starburst_orbit.py (rotating orbit sweep) and
 * legacy/golden_spirograph.py (nested rotating arcs).
 *
 * Left:  dial ring, 8 major ticks, N/E/S/W labels, needle with tail, wind.
 * Right: big heading digits (0..359), big cardinal letter, wind speed and
 *        a mini needle.
 */
#include "oled_canvas.h"

#define CX 32
#define CY 60
#define R 24

static uint32_t heading_phase(const kso_state_t *s) {
    return (s->now_ms / 60u) & 31u;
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

/* Scaled-up text: each font pixel becomes a scale x scale block. */
static void draw_big(kso_canvas_t *c, int cx, int y, const char *t, int scale) {
    int len = 0;
    while (t[len] != '\0') len++;
    int x = cx - (len * 6 * scale - scale) / 2;
    for (int i = 0; i < len; i++) {
        unsigned char u = (unsigned char)t[i];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, true);
                }
            }
        }
        x += 6 * scale;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t a = heading_phase(s);

    /* dial ring, 64 points around the 32-phase circle */
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t p = (i * 32u) / 64u;
        int x = CX + (kso_sin32(p) * R) / 127;
        int y = CY - (kso_sin32(p + 8u) * R) / 127;
        kso_px(c, x, y, true);
    }
    /* 8 major ticks every 45 degrees */
    for (uint32_t k = 0; k < 8u; k++) {
        uint32_t p = k * 4u;
        int x0 = CX + (kso_sin32(p) * (R - 4)) / 127;
        int y0 = CY - (kso_sin32(p + 8u) * (R - 4)) / 127;
        int x1 = CX + (kso_sin32(p) * R) / 127;
        int y1 = CY - (kso_sin32(p + 8u) * R) / 127;
        kso_line(c, x0, y0, x1, y1, true);
    }
    kso_draw_text_centered(c, CX, CY - R - 9, "N", true);
    kso_draw_text_centered(c, CX, CY + R + 2, "S", true);
    kso_draw_text(c, 0, CY - 3, "W", true);
    kso_draw_text(c, 59, CY - 3, "E", true);

    /* needle + tail */
    int dx = kso_sin32(a);
    int dy = -kso_sin32(a + 8u);
    kso_line(c, CX, CY, CX + dx * (R - 5) / 127, CY + dy * (R - 5) / 127, true);
    kso_line(c, CX, CY, CX - dx * 8 / 127, CY - dy * 8 / 127, true);
    kso_fill_circle(c, CX, CY, 2, true);

    kso_draw_text_centered(c, 32, 106, "WIND", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 118, n, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const char *const CARD[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    uint32_t a = heading_phase(s);
    uint32_t deg = (a * 360u) / 32u;
    uint32_t idx = ((deg + 22u) / 45u) % 8u;

    kso_draw_text_centered(c, 32, 2, "HEADING", true);
    char n[4] = {
        (char)('0' + (deg / 100u) % 10u),
        (char)('0' + (deg / 10u) % 10u),
        (char)('0' + deg % 10u),
        '\0'
    };
    draw_big(c, 32, 16, n, 2);
    kso_draw_text_centered(c, 32, 36, "DEG", true);

    draw_big(c, 32, 48, CARD[idx], 3);

    kso_draw_text(c, 2, 96, "WIND", true);
    draw_u32(c, 30, 96, s->wpm);
    kso_draw_text(c, 48, 96, "KMH", true);

    /* mini needle */
    int dx = kso_sin32(a);
    int dy = -kso_sin32(a + 8u);
    kso_line(c, 32, 122, 32 + dx * 10 / 127, 122 + dy * 10 / 127, true);
    kso_px(c, 32, 122, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
