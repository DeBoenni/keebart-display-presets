// Animation: balanced
/*
 * PoC 224 — "Focus Mode" (OLED 64x128, Sofle Choc Pro).
 *
 * Do-not-disturb face. Pure function of the state snapshot: zero
 * mutable state, no statics. "Idle" means no key press for more than
 * 20 s (last_press_ms == 0 counts as idle since boot); the recency
 * subtraction now_ms - last_press_ms is wrap-safe unsigned.
 *
 * Left:  idle: big crescent moon + FOCUS + dim twinkling stars.
 *        active: the last key drawn big, flashing inverted for ~0.5 s
 *        after a press.
 * Right: idle mm:ss counter (blinking colon), or ACTIVE + ms since the
 *        last press; lock padlock glyphs, held-modifier chips, WPM.
 */
#include "oled_canvas.h"

#define IDLE_MS 20000u

static bool is_idle(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return true;
    return (s->now_ms - s->last_press_ms) > IDLE_MS;
}

static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return s->now_ms;
    return s->now_ms - s->last_press_ms;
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

/* 5x7 glyph scaled by `scale`, top-left at (x, y) */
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

static void mod_chip(kso_canvas_t *c, int x, int y, bool held, const char *label) {
    if (held) {
        kso_fill_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, false);
    } else {
        kso_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, true);
    }
}

/* padlock glyph, 9x9 at (x, y) */
static void padlock(kso_canvas_t *c, int x, int y, bool locked) {
    if (locked) kso_fill_rect(c, x, y + 3, 9, 6, true);
    else kso_rect(c, x, y + 3, 9, 6, true);
    kso_px(c, x + 2, y + 2, true);
    kso_px(c, x + 6, y + 2, true);
    kso_px(c, x + 1, y + 1, true);
    kso_px(c, x + 7, y + 1, true);
    kso_px(c, x + 2, y, true);
    kso_px(c, x + 3, y, true);
    kso_px(c, x + 4, y, true);
    kso_px(c, x + 5, y, true);
    kso_px(c, x + 6, y, true);
    if (locked) kso_px(c, x + 4, y + 5, false);         /* keyhole */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (is_idle(s)) {
        static const uint8_t SX[8] = {6, 15, 24, 48, 57, 42, 9, 52};
        static const uint8_t SY[8] = {10, 20, 8, 12, 22, 16, 28, 30};
        for (int i = 0; i < 8; i++) {                   /* dim twinkle */
            if (((now / 700u + (uint32_t)i * 3u) % 5u) < 2u) {
                kso_px(c, (int)SX[i], (int)SY[i], true);
            }
        }
        kso_fill_circle(c, 30, 52, 15, true);
        kso_fill_circle(c, 37, 46, 13, false);         /* crescent carve */
        kso_draw_text_centered(c, 32, 80, "FOCUS", true);
        kso_draw_text_centered(c, 32, 92, "DO NOT", true);
        kso_draw_text_centered(c, 32, 102, "DISTURB", true);
    } else {
        uint32_t since = since_press(s);
        kso_draw_text_centered(c, 32, 14, "ACTIVE", true);
        char k = s->last_key[0] ? s->last_key[0] : '?';
        if (since < 500u) {                            /* flash on press */
            bool block = ((now / 100u) & 1u) == 0u;
            kso_fill_rect(c, 18, 34, 28, 36, block);
            big_char(c, 22, 38, k, 4, !block);
        } else {
            big_char(c, 22, 38, k, 4, true);
        }
        kso_draw_text_centered(c, 32, 84, "LAST KEY", true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (is_idle(s)) {
        uint32_t sec = since_press(s) / 1000u;
        if (sec > 5999u) sec = 5999u;
        int mm = (int)(sec / 60u);
        int ss = (int)(sec % 60u);
        char t[6] = {
            (char)('0' + (mm / 10) % 10),
            (char)('0' + mm % 10),
            ':',
            (char)('0' + (ss / 10) % 10),
            (char)('0' + ss % 10),
            '\0'
        };
        kso_draw_text_centered(c, 32, 2, "FOCUS", true);
        bool colon = ((now / 500u) & 1u) == 0u;       /* blinking colon */
        int x = 32 - (5 * 12 - 2) / 2;
        for (int i = 0; i < 5; i++) {
            if (i == 2) {
                if (colon) {
                    kso_fill_rect(c, x + 3, 21, 4, 4, true);
                    kso_fill_rect(c, x + 3, 27, 4, 4, true);
                }
            } else {
                big_char(c, x, 16, t[i], 2, true);
            }
            x += 12;
        }
        kso_draw_text_centered(c, 32, 38, "IDLE", true);
    } else {
        uint32_t since = since_press(s);
        kso_draw_text_centered(c, 32, 2, "ACTIVE", true);
        if (((now / 100u) & 1u) == 0u) kso_hline(c, 8, 12, 48, true);
        kso_draw_text(c, 2, 20, "MS", true);
        draw_u32(c, 20, 20, since);
        if (((now / 200u) & 1u) == 0u) kso_fill_circle(c, 32, 36, 4, true);
        kso_draw_text_centered(c, 32, 44, "TYPING", true);
    }

    kso_draw_text(c, 2, 56, "LOCKS", true);
    padlock(c, 8, 66, (s->locks & KSO_LOCK_CAPS) != 0);
    padlock(c, 28, 66, (s->locks & KSO_LOCK_NUM) != 0);
    padlock(c, 48, 66, (s->locks & KSO_LOCK_SCROLL) != 0);
    kso_draw_text(c, 10, 80, "C", true);
    kso_draw_text(c, 30, 80, "N", true);
    kso_draw_text(c, 50, 80, "S", true);

    kso_draw_text(c, 2, 92, "MODS", true);
    mod_chip(c, 2, 102, (s->mods & KSO_MOD_CTRL) != 0, "C");
    mod_chip(c, 17, 102, (s->mods & KSO_MOD_SHIFT) != 0, "S");
    mod_chip(c, 32, 102, (s->mods & KSO_MOD_ALT) != 0, "A");
    mod_chip(c, 47, 102, (s->mods & KSO_MOD_GUI) != 0, "G");

    kso_draw_text(c, 2, 119, "WPM", true);
    draw_u32(c, 26, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
