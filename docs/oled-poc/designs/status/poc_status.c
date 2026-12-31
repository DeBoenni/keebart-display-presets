// Animation: events
/*
 * PoC 1 — "Status Minimal" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: redraws only on key presses / status changes, so it uses
 * almost no power. No use of now_ms for animation — pure reactive layout.
 *
 * Left:  layer pill, layer pips, live modifier dots, last-key chip.
 * Right: big WPM counter, total keypress counter, lock flags.
 */
#include "oled_canvas.h"

static void mod_dot(kso_canvas_t *c, int x, int y, bool active, const char *label) {
    if (active) {
        kso_fill_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, false);
    } else {
        kso_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Layer pill */
    kso_fill_round_rect(c, 2, 3, 60, 15, 4, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 7, lname, false);

    /* Layer pips: up to 8, active one is an elongated pill */
    uint8_t base = s->layer >= 8u ? (uint8_t)(s->layer - 7u) : 0u;
    int px = 6;
    for (uint8_t i = 0; i < 8u; i++) {
        if (base + i == s->layer) {
            kso_fill_round_rect(c, px, 24, 10, 4, 2, true);
            px += 13;
        } else {
            kso_fill_rect(c, px, 25, 3, 3, true);
            px += 7;
        }
    }

    kso_hline(c, 4, 36, 56, true);

    /* Modifiers as labeled chips */
    mod_dot(c, 2, 42, (s->mods & KSO_MOD_CTRL) != 0, "CTRL");
    mod_dot(c, 17, 42, (s->mods & KSO_MOD_SHIFT) != 0, "SHFT");
    mod_dot(c, 32, 42, (s->mods & KSO_MOD_ALT) != 0, "ALT");
    mod_dot(c, 47, 42, (s->mods & KSO_MOD_GUI) != 0, "GUI");

    /* Last key chip */
    kso_rect(c, 2, 60, 60, 18, true);
    if (s->last_key[0]) {
        kso_draw_text_centered(c, 32, 65, s->last_key, true);
    } else {
        kso_draw_text_centered(c, 32, 65, "READY", true);
    }

    /* Lock flags along the bottom */
    int x = 2;
    if (s->locks & KSO_LOCK_CAPS) { kso_draw_text(c, x, 118, "CAPS", true); x += 26; }
    if (s->locks & KSO_LOCK_NUM) { kso_draw_text(c, x, 118, "NUM", true); x += 22; }
    if (s->locks & KSO_LOCK_SCROLL) { kso_draw_text(c, x, 118, "SCR", true); }
    if (!(s->locks & (KSO_LOCK_CAPS | KSO_LOCK_NUM | KSO_LOCK_SCROLL))) {
        kso_draw_text_centered(c, 32, 118, "NO LOCKS", true);
    }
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

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 4, "WPM", true);

    /* Big WPM digits: scale the 5x7 font 3x */
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, 32 - w / 2 + (int)(p - n) * 18 + col * 3, 16 + row * 3, 3, 3, true);
                }
            }
        }
    }

    kso_hline(c, 4, 42, 56, true);

    /* Total keypresses, split by half */
    kso_draw_text(c, 2, 50, "KEYS", true);
    draw_u32(c, 38, 50, s->left_presses + s->right_presses);

    kso_draw_text(c, 2, 64, "L", true);
    draw_u32(c, 12, 64, s->left_presses);
    kso_draw_text(c, 36, 64, "R", true);
    draw_u32(c, 46, 64, s->right_presses);

    kso_hline(c, 4, 78, 56, true);

    /* Layer + last key echo */
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text(c, 2, 86, "LYR", true);
    kso_draw_text(c, 26, 86, lname, true);
    kso_draw_text(c, 2, 98, "KEY", true);
    if (s->last_key[0]) {
        kso_draw_text(c, 26, 98, s->last_key, true);
    } else {
        kso_draw_text(c, 26, 98, "-", true);
    }

    /* Locks */
    kso_draw_text(c, 2, 116, (s->locks & KSO_LOCK_CAPS) ? "[CAPS]" : "", true);
    kso_draw_text(c, 38, 116, (s->locks & KSO_LOCK_NUM) ? "[NUM]" : "", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
