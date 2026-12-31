// Animation: balanced
/*
 * PoC 223 — "Weather Icon Forecast" (OLED 64x128, Sofle Choc Pro).
 *
 * A cycling weather glyph with a big temperature on one half and a
 * 4-slot forecast strip on the other. Pure function of now_ms + state
 * (no mutable state). Weather type cycles every 4 s:
 * sun -> rain -> snow -> storm. The highlighted forecast slot is the
 * total press count mod 4, so every key press advances the strip; the
 * current slot is drawn inverted. wpm sets the precipitation slant.
 *
 * Left:  big animated 32 px glyph (spinning sun rays / falling rain /
 *        drifting snow / flashing bolt) + big temperature.
 * Right: 2x2 forecast slots with mini glyph + hi/lo, current slot
 *        inverted, countdown bar to the next change, WPM, marquee.
 */
#include "oled_canvas.h"

#define WX_PERIOD_MS 4000u

/* 0 sun, 1 rain, 2 snow, 3 storm */
static int wx_type(uint32_t now) {
    return (int)((now / WX_PERIOD_MS) % 4u);
}

static uint32_t hash8(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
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

static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void big_text_centered(kso_canvas_t *c, int cx, int y, const char *t,
                              int scale, bool on) {
    int len = 0;
    while (t[len]) len++;
    int w = len * 6 * scale - scale;
    int x = cx - w / 2;
    for (int i = 0; i < len; i++) {
        big_char(c, x, y, t[i], scale, on);
        x += 6 * scale;
    }
}

/* cloud blob ~20x11 px centered at (cx, cy) */
static void cloud(kso_canvas_t *c, int cx, int cy, bool on) {
    kso_fill_circle(c, cx - 6, cy + 2, 4, on);
    kso_fill_circle(c, cx, cy, 5, on);
    kso_fill_circle(c, cx + 6, cy + 2, 4, on);
    kso_fill_rect(c, cx - 6, cy + 2, 13, 4, on);
}

static void big_glyph(kso_canvas_t *c, const kso_state_t *s, int type) {
    uint32_t now = s->now_ms;
    if (type == 0) {                                   /* sun, spinning rays */
        kso_fill_circle(c, 32, 40, 9, true);
        kso_fill_circle(c, 32, 40, 5, false);
        for (int i = 0; i < 8; i++) {
            uint32_t a = now / 220u + (uint32_t)i * 4u;
            int x0 = 32 + (kso_sin32(a + 8u) * 11) / 127;
            int y0 = 40 + (kso_sin32(a) * 11) / 127;
            int x1 = 32 + (kso_sin32(a + 8u) * 15) / 127;
            int y1 = 40 + (kso_sin32(a) * 15) / 127;
            kso_line(c, x0, y0, x1, y1, true);
        }
    } else if (type == 1) {                            /* cloud + rain */
        cloud(c, 32, 33, true);
        int slant = (int)s->wpm / 24;                 /* wind from wpm */
        for (int i = 0; i < 4; i++) {
            int x = 22 + i * 6;
            int y = 44 + (int)((now / 110u + (uint32_t)i * 7u) % 12u);
            kso_line(c, x, y, x - slant / 2 - 1, y + 3, true);
        }
    } else if (type == 2) {                            /* cloud + snow */
        cloud(c, 32, 33, true);
        for (int i = 0; i < 6; i++) {
            int x = 20 + i * 5 +
                    (kso_sin32(now / 500u + (uint32_t)i * 9u) * 2) / 127;
            int y = 44 + (int)((now / 160u + (uint32_t)i * 11u) % 12u);
            kso_px(c, x, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y + 1, true);
        }
    } else {                                           /* storm bolt */
        cloud(c, 32, 33, true);
        if ((now / 180u) % 4u != 3u) {
            kso_line(c, 34, 42, 29, 50, true);
            kso_line(c, 29, 50, 33, 50, true);
            kso_line(c, 33, 50, 28, 58, true);
        }
    }
}

/* mini ~10 px glyph for a forecast slot, animated */
static void mini_glyph(kso_canvas_t *c, int cx, int cy, int type, uint32_t now,
                       bool on) {
    if (type == 0) {
        kso_fill_circle(c, cx, cy, 3, on);
        for (int i = 0; i < 4; i++) {
            uint32_t a = now / 220u + (uint32_t)i * 8u;
            kso_px(c, cx + (kso_sin32(a + 8u) * 5) / 127,
                      cy + (kso_sin32(a) * 5) / 127, on);
        }
    } else {
        kso_fill_rect(c, cx - 4, cy - 1, 9, 3, on);
        kso_fill_circle(c, cx - 2, cy - 2, 2, on);
        kso_fill_circle(c, cx + 2, cy - 2, 2, on);
        if (type == 1) {                                /* rain drops */
            for (int i = 0; i < 2; i++) {
                int y = cy + 4 + (int)((now / 110u + (uint32_t)i * 5u) % 3u);
                kso_px(c, cx - 2 + i * 4, y, on);
            }
        } else if (type == 2) {                         /* snow flakes */
            for (int i = 0; i < 3; i++) {
                int y = cy + 4 + (int)((now / 160u + (uint32_t)i * 3u) % 3u);
                kso_px(c, cx - 3 + i * 3, y, on);
            }
        } else {                                       /* bolt blink */
            if ((now / 180u) % 4u != 3u) {
                kso_line(c, cx + 1, cy + 3, cx - 2, cy + 6, on);
                kso_line(c, cx - 2, cy + 6, cx + 1, cy + 8, on);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int type = wx_type(now);
    int temp = 16 + (int)((now / WX_PERIOD_MS) % 9u) +
               (kso_sin32(now / 900u) * 2) / 127;

    kso_draw_text_centered(c, 32, 2, "NOW", true);
    big_glyph(c, s, type);

    kso_draw_text_centered(c, 32, 64, "TEMP", true);
    char tb[4] = {
        (char)('0' + (temp / 10) % 10),
        (char)('0' + temp % 10),
        'C',
        '\0'
    };
    big_text_centered(c, 32, 76, tb, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t base = now / WX_PERIOD_MS;
    uint32_t cur = (s->left_presses + s->right_presses) % 4u;

    kso_draw_text_centered(c, 32, 2, "FORECAST", true);

    for (int i = 0; i < 4; i++) {
        int x0 = (i & 1) ? 32 : 1;
        int y0 = (i & 2) ? 44 : 13;
        bool inv = ((uint32_t)i == cur);
        bool on = !inv;
        if (inv) kso_fill_round_rect(c, x0, y0, 31, 30, 4, true);
        else kso_round_rect(c, x0, y0, 31, 30, 4, true);

        uint32_t h = hash8(base + 1u + (uint32_t)i * 77u);
        int wtype = (int)((base + 1u + (uint32_t)i) % 4u);
        int hi = 15 + (int)(h % 9u);
        int lo = hi - 4 - (int)((h >> 8) % 4u);

        mini_glyph(c, x0 + 15, y0 + 10, wtype, now, on);
        char hb[6] = {
            (char)('0' + (hi / 10) % 10),
            (char)('0' + hi % 10),
            '/',
            (char)('0' + (lo / 10) % 10),
            (char)('0' + lo % 10),
            '\0'
        };
        kso_draw_text_centered(c, x0 + 15, y0 + 21, hb, on);
    }

    /* countdown bar to the next weather change */
    kso_draw_text(c, 2, 82, "NEXT", true);
    uint32_t frac = now % WX_PERIOD_MS;
    int fw = (int)(frac * 34u / WX_PERIOD_MS);
    kso_rect(c, 26, 82, 36, 8, true);
    if (fw > 0) kso_fill_rect(c, 27, 83, fw, 6, true);

    kso_draw_text(c, 2, 96, "WPM", true);
    draw_u32(c, 26, 96, s->wpm);

    kso_draw_marquee_centered(c, 0, 64, 118, "TODAY 19C RAIN LATER  ", now, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
