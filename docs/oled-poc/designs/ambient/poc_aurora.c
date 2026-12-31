// Animation: balanced
/*
 * PoC 9 — "Aurora" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, 2 fps after 10 s idle. Each curtain is
 * drawn column by column: the band top is the sum of two sines and the band
 * below it is a dotted run at least 6 px long, so the sky keeps moving even
 * when the amplitude sits at its floor. Amplitude follows wpm, never zero.
 *
 * Left:  three curtains over a star field, label at the foot.
 * Right: two curtains, WPM bars, layer pill on top.
 */
#include "oled_canvas.h"

#define AURORA_MIN_AMP 10
#define CURTAIN_STEP 2

/* Fixed star table: x, y. A star's twinkle beat comes from its index. */
static const uint8_t STARS[14][2] = {
    { 5, 6 }, { 14, 12 }, { 23, 5 }, { 33, 9 }, { 41, 4 }, { 55, 11 }, { 59, 20 },
    { 9, 26 }, { 19, 20 }, { 29, 25 }, { 46, 18 }, { 37, 30 }, { 51, 28 }, { 3, 16 }
};

/* Star field: every star is a pixel, one in seven grows a short cross. */
static void star_field(kso_canvas_t *c, uint32_t t) {
    for (int i = 0; i < 14; i++) {
        int x = STARS[i][0];
        int y = STARS[i][1];
        kso_px(c, x, y, true);
        if ((t / 500u + (uint32_t)i) % 7u == 0u) {
            kso_px(c, x, y - 1, true);
            kso_px(c, x + 1, y, true);
        }
    }
}

/* Curtain k: top follows the sum of two sines, the run below it stays dotted. */
static void curtain(kso_canvas_t *c, uint32_t t, int k, int base, int amp) {
    uint32_t phase = (uint32_t)k * 13u;
    for (int x = 2; x < 62; x++) {
        /* the pair spans -190..190, so the sum is normalised by the same value */
        int w = kso_sin32(t / 900u + (uint32_t)x * 3u + phase)
              + kso_sin32(t / 420u + (uint32_t)x * 2u + phase / 2u) / 2;
        int top = base + w * amp / 190;
        /* the hem breathes between 6 and 9 px, so even a still column shows dots */
        int len = 6 + amp / 5 + (kso_sin32(t / 1100u + (uint32_t)x * 2u + phase) + 127) / 64;
        for (int y = 0; y < len; y += CURTAIN_STEP) {
            int py = top + y;
            if (py < 3 || py > 124) continue;             /* keep the frame edge clear */
            kso_px(c, x, py, true);
        }
        if ((x & 3) == 0) kso_px(c, x, top + len, true);  /* brighter hem line */
    }
}

/* Amplitude in px: grows with typing speed and never reaches zero. */
static int aurora_amp(const kso_state_t *s) {
    return AURORA_MIN_AMP + (int)s->wpm / 4;
}

/* Eight bars; the ripple keeps them moving and the floor keeps them visible. */
static void wpm_bars(kso_canvas_t *c, const kso_state_t *s) {
    int level = 6 + (int)s->wpm / 5;                  /* 6..26 px */
    if (level > 26) level = 26;
    for (int i = 0; i < 8; i++) {
        int ripple = 160 + kso_sin32(s->now_ms / 120u + (uint32_t)i * 4u);
        int h = level * ripple / 287;                 /* 11..100 % of level */
        if (h < 2) h = 2;
        kso_fill_rect(c, 3 + i * 8, 110 - h, 5, h, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int amp = aurora_amp(s);

    /* three bands at 34 / 62 / 90 px: each one hangs lower and swings wider */
    star_field(c, s->now_ms);
    curtain(c, s->now_ms, 0, 34, amp / 2 + 4);
    curtain(c, s->now_ms, 1, 62, amp / 3 + 4);
    curtain(c, s->now_ms, 2, 90, amp / 4 + 3);
    kso_draw_text_centered(c, 32, 118, "AURORA", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int amp = aurora_amp(s);

    /* two curtains stacked over the bars, pill last so nothing covers the name */
    curtain(c, s->now_ms, 3, 36, amp / 2 + 4);
    curtain(c, s->now_ms, 4, 64, amp / 3 + 4);
    wpm_bars(c, s);

    /* the pill sits on top of the curtains so the label always stays readable */
    kso_fill_round_rect(c, 4, 5, 56, 15, 4, true);
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 6, 52, 9, name, s->now_ms, false);

    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 118, "WPM", true);
    kso_draw_text(c, 26, 118, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
