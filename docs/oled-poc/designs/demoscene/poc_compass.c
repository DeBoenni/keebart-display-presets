// Animation: balanced
/*
 * PoC 93 — "Compass" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a needle ticks around the dial with now_ms; wpm is shown
 * as wind speed. Inspired by TurtleAnimations legacy/starburst_orbit.py
 * (rotating orbit sweep) and legacy/golden_spirograph.py (nested rotating
 * arcs).
 *
 * Left:  dial ring, 8 major ticks, N/E/S/W labels, needle with tail, wind.
 * Right: big heading digits (0..359), big cardinal letter, wind speed and
 *        a mini needle.
 *
 * Motion: the needle no longer spins linearly — it ticks cardinal to
 * cardinal (400 ms per 45-degree segment, 3200 ms per full turn, all
 * quantized to 100 ms): a 100 ms anticipation dip one phase step back at
 * each cardinal, then an ease-in-out sweep that lands exactly on the next
 * cardinal. Hero: the needle. Support: heading digits and the big cardinal
 * letter, which pops with ease-out-back for 200 ms after each tick
 * (follow-through). Texture: the dial ring shimmers with a slow
 * Bayer-dithered twinkle staggered per dot; major ticks keep a 200 ms
 * dithered afterglow where the needle just passed.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define CX 32
#define CY 60
#define R 24

/* Needle phase (0..31): eased cardinal ticks with an anticipation dip.
 * Frame index is 100 ms quantized; 4 frames (400 ms) per 45-degree segment. */
static uint32_t needle_phase(const kso_state_t *s) {
    uint32_t f = s->now_ms / 100u;
    uint32_t card = (f / 4u) * 4u;          /* last cardinal phase */
    uint32_t within = f % 4u;               /* frames into the segment */
    if (within == 0u) return (card + 31u) & 31u; /* anticipation: dip 1 step back */
    int e = kmo_ease_in_out(within * 100u, 400u);
    return (card + (uint32_t)(5 * e / 1000)) & 31u;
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
    uint32_t a = needle_phase(s);

    /* dial ring, 64 points around the 32-phase circle; slow Bayer twinkle
     * (texture layer), staggered per dot, 500 ms quantized */
    for (uint32_t i = 0; i < 64u; i++) {
        uint32_t p = (i * 32u) / 64u;
        int x = CX + (kso_sin32(p) * R) / 127;
        int y = CY - (kso_sin32(p + 8u) * R) / 127;
        uint32_t tw = (i * 7u + s->now_ms / 500u) % 16u;
        if (tw < 12u) kso_px(c, x, y, true);
        else kmo_dither_px(c, x, y, 6);
    }
    /* 8 major ticks every 45 degrees */
    for (uint32_t k = 0; k < 8u; k++) {
        uint32_t p = k * 4u;
        int x0 = CX + (kso_sin32(p) * (R - 4)) / 127;
        int y0 = CY - (kso_sin32(p + 8u) * (R - 4)) / 127;
        int x1 = CX + (kso_sin32(p) * R) / 127;
        int y1 = CY - (kso_sin32(p + 8u) * R) / 127;
        kso_line(c, x0, y0, x1, y1, true);
        /* Follow-through: 200 ms dithered afterglow inside the ring where
         * the needle just passed (1 phase step ~ 100 ms). */
        uint32_t d = (a - p) & 31u;
        if (d < 2u) {
            int xa = CX + (kso_sin32(p) * (R - 6)) / 127;
            int ya = CY - (kso_sin32(p + 8u) * (R - 6)) / 127;
            kmo_dither_px(c, xa, ya, 12 - (int)d * 6);
        }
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
    uint32_t a = needle_phase(s);
    uint32_t deg = (a * 360u) / 32u;
    uint32_t idx = ((deg + 22u) / 45u) % 8u;
    uint32_t within = (s->now_ms / 100u) % 4u;

    kso_draw_text_centered(c, 32, 2, "HEADING", true);
    char n[4] = {
        (char)('0' + (deg / 100u) % 10u),
        (char)('0' + (deg / 10u) % 10u),
        (char)('0' + deg % 10u),
        '\0'
    };
    draw_big(c, 32, 16, n, 2);
    kso_draw_text_centered(c, 32, 36, "DEG", true);

    /* Follow-through: the cardinal letter pops with ease-out-back for
     * 200 ms after each tick, then rests. */
    int pop = 0;
    if (within < 2u) {
        pop = (1000 - kmo_ease_out_back(within * 100u, 200u)) * 2 / 1000;
        if (pop < 0) pop = 0;
    }
    draw_big(c, 32, 48 + pop, CARD[idx], 3);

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
