// Animation: balanced
/*
 * PoC 3 — "Wave" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttles to 2 fps after 10 s idle,
 * sleeps after 60 s and wakes on input. The wave amplitude is driven by
 * recent typing: time since last_press_ms and wpm.
 *
 * Left:  wave + layer name + last key.
 * Right: wave + WPM history bars.
 */
#include "oled_canvas.h"

/* Typing energy 0..8 based on recency and speed. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;                    /* 0..~10 */
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2500u) e += (int)((2500u - since) / 400u);  /* +0..6 */
    }
    if (e > 8) e = 8;
    return e;
}

static void draw_wave(kso_canvas_t *c, const kso_state_t *s, int y_mid, int amp_max) {
    int e = energy_of(s);
    int amp = amp_max * e / 8;                   /* 0..amp_max */
    if (amp < 1) amp = 1;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        /* two overlapping sines travelling at different speeds */
        int ph1 = s->now_ms / 130u + (uint32_t)x * 2u;
        int ph2 = s->now_ms / 310u + (uint32_t)x;
        int y = y_mid
              + (kso_sin32(ph1) * amp) / 127
              + (kso_sin32(ph2) * amp / 2) / 127;
        if (y < 2) y = 2;
        if (y > (int)KSO_HEIGHT - 3) y = (int)KSO_HEIGHT - 3;
        kso_px(c, x, y, true);
        if (e >= 5) kso_px(c, x, y + 1, true);   /* thicker wave when energetic */
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_wave(c, s, 70, 40);

    kso_fill_round_rect(c, 2, 4, 60, 15, 4, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 8, lname, false);

    if (s->last_key[0]) {
        kso_rect(c, 2, 106, 60, 18, true);
        kso_draw_text_centered(c, 32, 111, s->last_key, true);
    }
    kso_draw_text_centered(c, 32, 122, "WAVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_wave(c, s, 40, 26);

    /* WPM history bars, sampled once per second (bounded statics) */
    static uint8_t history[10];
    static uint32_t sampled;
    if (s->now_ms - sampled >= 1000u || s->now_ms < sampled) {
        sampled = s->now_ms;
        for (int i = 0; i < 9; i++) history[i] = history[i + 1];
        history[9] = s->wpm;
    }
    for (int i = 0; i < 10; i++) {
        int h = 1 + (history[i] > 120 ? 120 : history[i]) / 4;
        kso_fill_rect(c, 2 + i * 6, 118 - h, 4, h, true);
    }

    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 0, 2, "WPM", true);
    kso_draw_text(c, 26, 2, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
