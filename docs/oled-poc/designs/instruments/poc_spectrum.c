// Animation: always
/*
 * PoC 23 — "Spectrum" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode, ~10 fps. Band heights mix sines running at different rates and
 * are scaled by wpm, so the analyser rests on a small ripple when typing
 * stops. Peak caps hang above the bands and fall one row per 30 ms.
 *
 * Left:  twelve narrow bands with falling peak caps.
 * Right: eight wide bands, a peak label and a ticked floor line.
 */
#include "oled_canvas.h"

#define SP_N     12                 /* narrow bands on the left */
#define SP_W     8                  /* wide bands on the right */
#define SP_BASE  110                /* band floor, y */
#define SP_TALL  96                 /* tallest band, px */

static uint8_t sp_cap[SP_N];        /* left peak caps, px above the floor */
static uint8_t sp_cap_w[SP_W];      /* right peak caps */
static uint32_t sp_ms;
static uint32_t sp_ms_w;

/* Typing energy 30..SP_TALL, full height at 120 wpm. */
static int sp_amp(const kso_state_t *s) {
    int w = (int)s->wpm;
    if (w > 120) w = 120;
    return 30 + w * (SP_TALL - 30) / 120;
}

/* Band height 1..SP_TALL from sines that each band samples at its own phase. */
static int sp_band(const kso_state_t *s, int i, int narrow) {
    uint32_t slow = narrow ? 55u : 71u;
    uint32_t fast = narrow ? 97u : 43u;
    uint32_t step = narrow ? 3u : 4u;
    int a = kso_sin32(s->now_ms / slow + (uint32_t)i * step);
    int b = kso_sin32(s->now_ms / fast + (uint32_t)i * (step + 4u));
    int mix;
    if (narrow) {
        int c = kso_sin32(s->now_ms / 173u + (uint32_t)i * 7u);
        mix = (a * 2 + b + c) / 4;
    } else {
        mix = (a + b) / 2;
    }
    int h = sp_amp(s) * (191 + mix / 2) / 254;          /* half height to full */
    return h < 1 ? 1 : h;
}

/* One band plus its cap; the cap falls one row per 30 ms of elapsed time. */
static void sp_draw(kso_canvas_t *c, int x, int w, int h, uint8_t *cap, int fall) {
    kso_fill_rect(c, x, SP_BASE - h, w, h, true);
    int cap0 = (int)*cap;
    if (h >= cap0) {
        cap0 = h;
    } else {
        cap0 -= fall;
        if (cap0 < h) cap0 = h;
    }
    *cap = (uint8_t)cap0;
    kso_hline(c, x, SP_BASE - cap0 - 3, w, true);       /* cap floats above the band */
}

static void sp_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t dt = s->now_ms - sp_ms;
    sp_ms = s->now_ms;
    int fall = (int)(dt / 30u);
    if (fall > SP_TALL) fall = SP_TALL;

    for (int i = 0; i < SP_N; i++) {
        sp_draw(c, 2 + i * 5, 4, sp_band(s, i, 1), &sp_cap[i], fall);
    }
    kso_hline(c, 0, SP_BASE + 1, 64, true);             /* floor line */
    kso_fill_round_rect(c, 2, 2, 60, 14, 4, true);      /* header band */
    kso_draw_text_centered(c, 32, 6, "SPEC", false);

    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 116, "WPM", true);
    kso_draw_text(c, 26, 116, n, true);
}

static void sp_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t dt = s->now_ms - sp_ms_w;
    sp_ms_w = s->now_ms;
    int fall = (int)(dt / 25u);
    if (fall > SP_TALL) fall = SP_TALL;

    int top = 0;
    for (int i = 0; i < SP_W; i++) {
        int h = sp_band(s, i, 0);
        sp_draw(c, 3 + i * 7, 6, h, &sp_cap_w[i], fall);
        if ((int)sp_cap_w[i] > top) top = (int)sp_cap_w[i];
    }

    char n[4] = {                                      /* tallest cap, three digits */
        (char)('0' + top / 100),
        (char)('0' + (top / 10) % 10),
        (char)('0' + top % 10),
        '\0'
    };
    kso_draw_text(c, 2, 2, "PK", true);
    kso_draw_text(c, 20, 2, n, true);

    kso_hline(c, 0, SP_BASE + 1, 64, true);             /* floor line with band ticks */
    for (int i = 0; i < SP_W; i++) {
        kso_vline(c, 5 + i * 7, SP_BASE + 2, 3, true);
    }
    kso_draw_text_centered(c, 32, 116, "SPECTRUM", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) sp_left(c, s);
    else sp_right(c, s);
}
