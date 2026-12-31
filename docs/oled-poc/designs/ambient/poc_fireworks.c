// Animation: always
/*
 * PoC 4 — "Sylvester Fireworks" (OLED 64x128, Sofle Choc Pro).
 *
 * New Year fireworks, fully driven by now_ms (stateless, deterministic).
 * Left:  twinkling starfield + two rockets that launch, rise and burst.
 * Right: one big centered burst + scrolling "HAPPY NEW YEAR" marquee.
 */
#include "oled_canvas.h"

#define FW_CYCLE_MS 4200u
#define FW_RISE_MS 900u
#define FW_BURST_MS 1600u

/* Particle burst: 14 sparks radiating from (cx,cy), falling with "gravity". */
static void fw_burst(kso_canvas_t *c, int cx, int cy, uint32_t age, uint32_t seed) {
    if (age >= FW_BURST_MS) return;
    for (int i = 0; i < 14; i++) {
        uint32_t ph = (uint32_t)i * 2u + (seed & 7u);   /* direction 0..31 */
        int dx = kso_sin32(ph);
        int dy = kso_sin32(ph + 8u);                    /* cos via phase shift */
        uint32_t speed = 34u + (uint32_t)(seed % 3u) * 10u;
        int dist = (int)(age * speed / FW_BURST_MS);
        int x = cx + dx * dist / 127;
        int y = cy + dy * dist / 127 + (int)(age * age / 120000u);
        /* sparks twinkle out toward the end of the burst */
        bool on = age < 1100u || (((age / 90u) + (uint32_t)i) & 1u) == 0u;
        if (on) {
            kso_px(c, x, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y + 1, true);
            kso_px(c, x + 1, y + 1, true);
        }
    }
    if (age < 300u) kso_fill_circle(c, cx, cy, 3, true);   /* flash core */
}

/* One rocket cycle: rise during FW_RISE_MS, then burst at the apex. */
static void fw_rocket(kso_canvas_t *c, uint32_t now_ms, uint32_t offset,
                      int x, int apex_y, uint32_t seed) {
    uint32_t ph = (now_ms + offset) % FW_CYCLE_MS;
    if (ph < FW_RISE_MS) {
        /* rising rocket: bright head + fading trail down to the ground */
        int head_y = 120 - (int)(ph * (uint32_t)(120 - apex_y) / FW_RISE_MS);
        kso_px(c, x, head_y, true);
        kso_px(c, x - 1, head_y + 1, true);
        kso_px(c, x + 1, head_y + 1, true);
        for (int y = head_y + 2; y <= 120; y++) {
            if (((uint32_t)y & 1u) == 0u || y - head_y < 6) kso_px(c, x, y, true);
        }
    } else if (ph < FW_RISE_MS + FW_BURST_MS) {
        fw_burst(c, x, apex_y, ph - FW_RISE_MS, seed);
    }
}

static void starfield(kso_canvas_t *c, uint32_t now_ms) {
    static const uint8_t STARS[10][3] = {
        {5, 8, 23}, {17, 14, 31}, {30, 6, 19}, {44, 11, 29},
        {57, 18, 23}, {10, 30, 37}, {26, 26, 21}, {50, 34, 31},
        {37, 40, 17}, {60, 48, 27},
    };
    for (unsigned i = 0; i < 10u; i++) {
        uint32_t period = (uint32_t)STARS[i][2] * 90u;
        uint32_t phase = ((now_ms + i * 370u) % period) * 16u / period;
        if (phase >= 3u) kso_px(c, STARS[i][0], STARS[i][1], true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    starfield(c, s->now_ms);
    /* two rockets on staggered cycles */
    fw_rocket(c, s->now_ms, 0u, 14, 30, 5u);
    fw_rocket(c, s->now_ms, FW_CYCLE_MS / 2u, 46, 42, 19u);
    /* ground line */
    kso_hline(c, 0, 121, 64, true);
    kso_draw_text_centered(c, 32, 2, "HNY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    starfield(c, s->now_ms + 900u);
    /* one big central burst on a 3 s cycle */
    uint32_t ph = s->now_ms % 3000u;
    if (ph < 400u) {
        /* rising shell */
        int y = 108 - (int)(ph * 60u / 400u);
        kso_px(c, 32, y, true);
        kso_px(c, 32, y + 1, true);
    } else if (ph < 400u + FW_BURST_MS) {
        fw_burst(c, 32, 48, ph - 400u, (uint32_t)(s->now_ms / 3000u) * 7u + 3u);
    }
    kso_hline(c, 0, 100, 64, true);
    kso_draw_marquee_centered(c, 2, 60, 106, "HAPPY NEW YEAR * 2027", s->now_ms, true);
    kso_draw_marquee_centered(c, 2, 60, 118, "HAPPY NEW YEAR * 2027", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
