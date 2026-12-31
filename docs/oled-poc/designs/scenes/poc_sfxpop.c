// Animation: events
/*
 * PoC 215 — "Manga SFX Pop" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: the SFX word index advances with the total press count, and
 * an impact frame pops for ~900 ms after a press (from last_press_ms vs
 * now_ms); between events the frame is static.
 *
 * Left:  the current SFX word (DON! / PIKA! / GOGO! / KYAA!) at 3x in two rows;
 *        while popping, a filled impact plate with the word inverted plus a
 *        jagged starburst around it.
 * Right: the same word persistent at 2x inside a box, the press count big,
 *        and a last-key chip along the bottom.
 */
#include "oled_canvas.h"

static const char *const WORDS[4] = { "DON!", "PIKA!", "GOGO!", "KYAA!" };

/* Impact frame: within 900 ms after a press (wrap-safe guard). */
static bool pop_active(const kso_state_t *s) {
    return s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
           (s->now_ms - s->last_press_ms) < 900u;
}

/* Integer-scaled 5x7 text: every font pixel becomes a scale x scale block. */
static void draw_text_scale(kso_canvas_t *c, int x, int y, const char *t, int scale, bool on) {
    for (int n = 0; t[n]; n++) {
        unsigned char u = (unsigned char)t[n];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + n * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, on);
                }
            }
        }
    }
}

/* 3x SFX word in two rows (first 3 glyphs, then the rest), centered. */
static void draw_word3(kso_canvas_t *c, const char *w, bool on) {
    char top[4] = { w[0], w[1], w[2], '\0' };
    int n = 0;
    while (w[n]) n++;
    char bot[3];
    int bn = n - 3;
    if (bn > 2) bn = 2;
    for (int i = 0; i < bn; i++) bot[i] = w[3 + i];
    bot[bn] = '\0';
    draw_text_scale(c, 32 - kso_text_width(top) * 3 / 2, 28, top, 3, on);
    if (bn > 0) draw_text_scale(c, 32 - kso_text_width(bot) * 3 / 2, 52, bot, 3, on);
}

/* Decimal into buf (>= 11 bytes); returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    const char *w = WORDS[total % 4u];
    bool pop = pop_active(s);

    if (pop) {
        /* impact frame: filled plate, inverted word, jagged burst */
        kso_fill_rect(c, 2, 20, 60, 60, true);
        draw_word3(c, w, false);
        for (int k = 0; k < 16; k++) {
            int a = (k * 32) / 16;
            int r1 = 26 + ((k & 1) ? 6 : 0);
            int ux = kso_sin32((uint32_t)a);
            int uy = -kso_sin32((uint32_t)a + 8u);
            kso_line(c, 32 + ux * 24 / 127, 50 + uy * 24 / 127,
                        32 + ux * r1 / 127, 50 + uy * r1 / 127, true);
        }
    } else {
        kso_rect(c, 2, 20, 60, 60, true);
        draw_word3(c, w, true);
    }

    kso_draw_text_centered(c, 32, 4, "SFX POP", true);
    kso_draw_text_centered(c, 32, 92, w, true);
    char buf[11];
    kso_draw_text(c, 4, 112, "HITS", true);
    kso_draw_text(c, 32, 112, fmt_u32(buf, total), true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    const char *w = WORDS[total % 4u];

    /* persistent word at 2x inside a box */
    kso_rect(c, 1, 8, 62, 26, true);
    draw_text_scale(c, 32 - kso_text_width(w), 14, w, 2, true);

    /* press count, 3x when it fits the 56 px content width */
    char buf[11];
    const char *num = fmt_u32(buf, total);
    int sc = kso_text_width(num) * 3 > 56 ? 2 : 3;
    kso_draw_text(c, 4, 44, "HITS", true);
    draw_text_scale(c, 32 - kso_text_width(num) * sc / 2, 52, num, sc, true);

    /* last-key chip */
    kso_round_rect(c, 2, 92, 60, 20, 5, true);
    const char *key = s->last_key[0] ? s->last_key : "READY";
    kso_draw_marquee_centered(c, 5, 54, 99, key, 0u, true);
    kso_draw_text_centered(c, 32, 120, "SFX", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
