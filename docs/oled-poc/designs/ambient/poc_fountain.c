// Animation: balanced
/*
 * PoC 66 — "Fountain" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Several particle streams launch from the bottom center and
 * fly ballistic under gravity, fading with age. Every particle is a pure
 * function of now_ms: launch angle and speed come from a hash of its index,
 * age = now_ms mod period — no simulation state. Inspired by
 * TurtleAnimations physics/engine.py (neon particle fountain: particles
 * spawned at the bottom with an upward velocity plus gravity).
 *
 * Left:  five dotted streams arcing up from a nozzle, dimming with age.
 * Right: stream count plus a max-height bar driven by WPM.
 */
#include "oled_canvas.h"

#define FO_STREAMS 5
#define FO_PER_STREAM 12
#define FO_PERIOD10 260u   /* 2.6 s cycle in 10 ms ticks */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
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

static void render_fountain(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t10 = s->now_ms / 10u;

    for (int sidx = 0; sidx < FO_STREAMS; sidx++) {
        uint32_t h = hash32((uint32_t)sidx * 733u + 31u);
        uint32_t ph = ((h & 7u) + 28u) & 31u;        /* fan around straight up */
        int sp = 120 + (int)((h >> 8) % 80u);         /* 120..199 (1/256 px per 10 ms) */
        uint32_t off = (h >> 16) % FO_PERIOD10;
        for (int j = 0; j < FO_PER_STREAM; j++) {
            uint32_t age = (t10 + off + (uint32_t)j * 9u) % FO_PERIOD10;
            uint32_t hv = hash32((uint32_t)sidx * 131u + (uint32_t)j * 17u + 5u);
            int vx = kso_sin32(ph) * sp / 127 + (int)(hv % 5u) - 2;
            int vy = kso_sin32(ph + 24u) * sp / 127;   /* -cos: negative = up */
            /* ballistic: x = x0 + vx*t, y = y0 + vy*t + g*t^2/2 (g = 1) */
            int x = (int)(32u * 256u) + vx * (int)age;
            int y = (int)(122u * 256u) + vy * (int)age + (int)(age * age / 2u);
            int px = x >> 8, py = y >> 8;
            if (age < 65u) kso_fill_rect(c, px, py, 2, 2, true);       /* young: bright */
            else if (age < 170u) kso_hline(c, px, py, 2, true);        /* mid */
            else kso_px(c, px, py, true);                             /* old: dim */
        }
    }

    kso_fill_rect(c, 29, 122, 7, 5, true);   /* nozzle */
    kso_hline(c, 0, 127, 64, true);          /* ground */
    kso_draw_text_centered(c, 32, 2, "FOUNTAIN", true);
}

static void render_stats(kso_canvas_t *c, const kso_state_t *s) {
    int maxh = 16 + (int)s->wpm;             /* px of max jet height */
    if (maxh > 100) maxh = 100;

    kso_draw_text_centered(c, 32, 2, "FOUNTAIN", true);

    /* max-height gauge: frame y 16..119, fill from bottom */
    kso_rect(c, 8, 16, 12, 104, true);
    kso_fill_rect(c, 10, 118 - maxh, 8, maxh, true);
    /* dark sparkles rising inside the filled bar so the half always animates */
    for (int i = 0; i < 5; i++) {
        uint32_t ph = s->now_ms / 30u + (uint32_t)i * 37u;
        int sy = 118 - (int)(ph % 100u);
        kso_hline(c, 11 + (int)(hash32(ph) % 6u), sy, 2, false);
    }

    kso_draw_text(c, 26, 20, "MAXH", true);
    draw_u32(c, 26, 30, (uint32_t)maxh);
    kso_draw_text(c, 26, 48, "STRM", true);
    draw_u32(c, 26, 58, FO_STREAMS);
    kso_draw_text(c, 2, 108, "WPM", true);
    draw_u32(c, 30, 108, (uint32_t)s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_fountain(c, s);
    else render_stats(c, s);
}
