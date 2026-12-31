// Animation: always
/*
 * PoC 22 — "Wind" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: free-running field. Streak speed and the gust envelope follow
 * wpm + typing recency, so the air calms down when typing stops.
 *
 * Left:  horizontal streak lines sweep left across the half at per-streak
 *        speeds; a slow per-streak gust swells and relaxes each one.
 * Right: layered dune contour curves breathing near the bottom, with a WPM
 *        readout and vertical speed bars scaled by wind speed.
 */
#include "oled_canvas.h"

/* Wind speed 1..8 from wpm + typing recency. */
static int wind_speed(const kso_state_t *s) {
    int w = 1 + (int)s->wpm / 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 3000u) w += (int)((3000u - since) / 500u);
    }
    if (w > 8) w = 8;
    return w;
}

/* Ten streaks sweeping left; fast ones get a second pixel row. */
static void streaks(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 25u;
    int base = wind_speed(s);
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 555u;
        int len = 6 + (int)((n >> 6) % 15u);          /* 6..20 px */
        int y = 8 + i * 12 +
                (kso_sin32(s->now_ms / 700u + (uint32_t)i * 5u) * 2) / 127;
        int speed = base + (int)((n >> 2) & 3u);
        int gust = (kso_sin32(s->now_ms / 47u + (uint32_t)i * 13u) * speed) / 254;
        int eff = speed + gust;
        if (eff < 1) eff = 1;
        int period = (int)KSO_WIDTH + len + 8;
        int d = (int)((t * (uint32_t)eff + (n >> 9)) % (uint32_t)period);
        int x = (int)KSO_WIDTH - d;
        kso_hline(c, x, y, len, true);
        if (eff >= 6) kso_hline(c, x + 2, y + 1, len - 4, true);
    }
}

/* Four dune contour curves breathing near the bottom. */
static void dunes(kso_canvas_t *c, const kso_state_t *s) {
    for (int l = 0; l < 4; l++) {
        int yb = 124 - l * 9;
        int amp = 2 + l;
        uint32_t per = 90u + (uint32_t)l * 40u;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int y = yb + (kso_sin32(s->now_ms / per + (uint32_t)x * 3u +
                                    (uint32_t)l * 9u) * amp) / 64;
            kso_px(c, x, y, true);
        }
    }
}

/* Six vertical speed bars on the right, scaled by wind speed. */
static void speed_bars(kso_canvas_t *c, int wspd) {
    static const uint8_t PROF[6] = { 2, 4, 6, 8, 10, 12 };
    for (int i = 0; i < 6; i++) {
        int h = 2 + PROF[i] * wspd / 10;
        if (h > 36) h = 36;
        kso_fill_rect(c, 46 + i * 3, 72 - h, 2, h, true);
    }
}

static void wpm_digits(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "WIND", true);
    streaks(c, s);
    kso_draw_text_centered(c, 32, 120, "<<<", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 2, "WPM", true);
    wpm_digits(c, 26, 2, s->wpm);
    kso_draw_text(c, 2, 14, "SPD", true);
    speed_bars(c, wind_speed(s));
    dunes(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
