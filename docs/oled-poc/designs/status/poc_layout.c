// Animation: events
/*
 * PoC 76 — "Layout" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven layout indicator: redraws on layer change or keypress, no
 * clock animation. The legend takes the one-glyph-per-key idea from
 * TurtleAnimations interactive/keyboard_fireworks.py and fixes it into a
 * 10/9/7 QWERTY grid; the right half is a 4-row layer stack diagram.
 *
 * Left:  big layer name (2x, marquee when too long) + QWERTY legend rows.
 * Right: 4-row layer stack diagram with the active row inverted + layer number.
 */
#include "oled_canvas.h"

static const char *const LAYER_TAGS[4] = { "BASE", "NAV", "SYM", "FN" };

/* Decimal text for v without leading zeros; returns the length. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* One 5x7 glyph at 2x: ten pixels wide, fourteen tall. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* 2x text centered on cx; the 2x width is exactly 2 * kso_text_width(text). */
static void big_text(kso_canvas_t *c, int cx, int y, const char *text) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) big_glyph(c, x + i * 12, y, text[i]);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LAYER", true);
    kso_hline(c, 2, 11, 60, true);

    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    if (kso_text_width(nm) <= 60) {
        big_text(c, 32, 18, nm);
    } else {
        /* too long for 2x: scroll it in a frame instead */
        kso_rect(c, 1, 16, 62, 15, true);
        kso_draw_marquee_centered(c, 3, 58, 19, nm, s->now_ms, true);
    }

    /* QWERTY legend: 10 / 9 / 7 letter rows inside a frame */
    kso_draw_text_centered(c, 32, 38, "QWERTY", true);
    kso_rect(c, 1, 47, 62, 40, true);
    kso_draw_text_centered(c, 32, 53, "QWERTYUIOP", true);
    kso_draw_text_centered(c, 32, 65, "ASDFGHJKL", true);
    kso_draw_text_centered(c, 32, 77, "ZXCVBNM", true);

    kso_hline(c, 2, 96, 60, true);
    char num[12];
    fmt_u32(num, s->layer);
    kso_draw_text(c, 2, 104, "LAYER", true);
    kso_draw_text(c, 40, 104, num, true);
    kso_draw_text(c, 2, 116, "KEY", true);
    kso_draw_text(c, 26, 116, s->last_key[0] ? s->last_key : "-", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STACK", true);
    kso_hline(c, 2, 11, 60, true);

    /* 4-row layer diagram; the active row is filled with inverted text */
    for (int i = 0; i < 4; i++) {
        int y = 16 + i * 17;
        bool active = (int)s->layer == i;
        if (active) kso_fill_round_rect(c, 2, y, 60, 14, 3, true);
        else kso_round_rect(c, 2, y, 60, 14, 3, true);
        kso_draw_char(c, 8, y + 4, (char)('0' + i), !active);
        kso_draw_text(c, 18, y + 4, LAYER_TAGS[i], !active);
    }

    kso_hline(c, 2, 88, 60, true);
    char buf[6];
    buf[0] = 'L';
    fmt_u32(buf + 1, s->layer);
    big_text(c, 32, 96, buf);
    kso_draw_text_centered(c, 32, 118, "ACTIVE ROW", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
