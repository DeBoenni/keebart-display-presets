// Animation: events
/*
 * PoC 75 — "Link Panel" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven status panel: it only redraws when link state, typing or locks
 * change, so now_ms is read as a plain clock value, never as an animation
 * phase. The chain glyph is two interlocking rounded rects — the same
 * arc/link weaving idiom as TurtleAnimations legacy/arc_weave.py.
 *
 * Left:  big chain-link glyph, WPM-derived signal bars, USB/BLE pill.
 * Right: link uptime mm:ss, last key + age in seconds, layer-name marquee,
 *        link state dot.
 */
#include "oled_canvas.h"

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

/* mm:ss for a second count, always two digits per field. */
static void fmt_mmss(char *buf, uint32_t sec) {
    uint32_t mm = sec / 60u;
    uint32_t ss = sec % 60u;
    buf[0] = (char)('0' + (mm / 10u) % 10u);
    buf[1] = (char)('0' + mm % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (ss / 10u) % 10u);
    buf[4] = (char)('0' + ss % 10u);
    buf[5] = '\0';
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
    kso_draw_text_centered(c, 32, 2, "LINK", true);
    kso_hline(c, 2, 11, 60, true);

    /* chain glyph: two interlocking oval links with punched holes */
    kso_round_rect(c, 8, 36, 26, 16, 8, true);
    kso_round_rect(c, 30, 44, 26, 16, 8, true);
    kso_round_rect(c, 13, 40, 16, 8, 4, false);
    kso_round_rect(c, 35, 48, 16, 8, 4, false);

    /* signal bars from WPM: 1..5 bars */
    kso_draw_text_centered(c, 32, 68, "SIGNAL", true);
    int lit = 1;
    if (s->wpm >= 25u) lit++;
    if (s->wpm >= 50u) lit++;
    if (s->wpm >= 75u) lit++;
    if (s->wpm >= 100u) lit++;
    for (int i = 0; i < 5; i++) {
        int x = 6 + i * 11;
        int h = 5 + i * 4;
        if (i < lit) kso_fill_rect(c, x, 102 - h, 8, h, true);
        else kso_rect(c, x, 102 - h, 8, h, true);
    }
    kso_hline(c, 2, 103, 60, true);

    /* link medium pill, derived from press parity (deterministic) */
    const char *medium = ((s->left_presses + s->right_presses) & 1u) ? "BLE" : "USB";
    kso_round_rect(c, 12, 111, 40, 13, 6, true);
    kso_draw_text_centered(c, 32, 114, medium, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "UPTIME", true);

    char t[6];
    fmt_mmss(t, s->now_ms / 1000u);
    big_text(c, 32, 14, t);
    kso_hline(c, 2, 32, 60, true);

    /* wrap-safe last-key age; the idle harness frame has last_press in the future */
    bool have = s->last_press_ms != 0u && s->now_ms >= s->last_press_ms;
    uint32_t age = have ? (s->now_ms - s->last_press_ms) / 1000u : 0u;

    kso_draw_text(c, 3, 40, "KEY", true);
    kso_draw_text(c, 30, 40, s->last_key[0] ? s->last_key : "-", true);
    kso_draw_text(c, 3, 52, "AGE", true);
    if (have) {
        char a[8];
        int n = fmt_u32(a, age);
        a[n] = 'S';
        a[n + 1] = '\0';
        kso_draw_text(c, 30, 52, a, true);
    } else {
        kso_draw_text(c, 30, 52, "--", true);
    }
    kso_hline(c, 2, 64, 60, true);

    kso_draw_text(c, 3, 72, "LAYER", true);
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    kso_rect(c, 2, 82, 60, 13, true);
    kso_draw_marquee_centered(c, 3, 58, 85, nm, s->now_ms, true);

    bool active = s->wpm > 0u || (have && age < 5u);
    if (active) {
        kso_fill_circle(c, 8, 115, 3, true);
    } else {
        kso_px(c, 5, 115, true);
        kso_px(c, 11, 115, true);
        kso_px(c, 8, 112, true);
        kso_px(c, 8, 118, true);
    }
    kso_draw_text(c, 16, 112, active ? "LINK OK" : "STANDBY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
