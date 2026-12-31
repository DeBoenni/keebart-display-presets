// Animation: events
/*
 * PoC 954 — "Lever and Lamp" (OLED 64x128, Sofle Choc Pro).
 * Left:  a lever on a stone base flips with the parity of total keypresses; ON
 *        raises the arm and lights the lamp, OFF drops the arm and darkens it.
 * Right: the same state drives a door: open shows the swung panel and a lit
 *        doorway with floor spill, shut shows the closed panel; a caption prints
 *        OPEN or SHUT. Events mode only — no now_ms is read anywhere.
 */
#include "oled_canvas.h"

/* Lever state is pure press-count parity: odd total = ON. */
static int lv_on(const kso_state_t *s) {
    return ((s->left_presses + s->right_presses) & 1u) != 0u;
}

static void lv_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void lv_top_band(kso_canvas_t *c, const char *title, int on) {
    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text(c, 2, 3, title, true);
    kso_draw_text(c, 46, 3, on ? "ON" : "OFF", true);
}

static void lv_left(kso_canvas_t *c, const kso_state_t *s) {
    int on = lv_on(s);

    /* Stone base with brick courses. */
    kso_rect(c, 6, 92, 36, 25, true);
    kso_hline(c, 6, 100, 36, true);
    kso_hline(c, 6, 109, 36, true);
    kso_vline(c, 24, 92, 8, true);
    kso_vline(c, 15, 100, 9, true);
    kso_vline(c, 33, 100, 9, true);
    kso_vline(c, 24, 109, 8, true);

    /* Lever plate, arm and knob; the arm leans up-right when ON. */
    kso_fill_rect(c, 24, 88, 10, 4, true);
    int kx = on ? 45 : 13;
    int ky = on ? 70 : 76;
    kso_line(c, 29, 90, kx, ky, true);
    kso_line(c, 30, 91, kx + 1, ky + 1, true);
    kso_fill_circle(c, kx, ky, 3, true);
    kso_px(c, kx, ky, false);

    /* Wire from the plate up to the lamp; doubled when ON. */
    kso_line(c, 29, 86, 46, 42, true);
    if (on) kso_line(c, 30, 87, 47, 43, true);

    /* Lamp: solid glow with rays when ON, hollow ring when OFF. */
    if (on) {
        kso_fill_circle(c, 50, 32, 8, true);
        kso_fill_circle(c, 50, 32, 5, false);
        kso_fill_circle(c, 50, 32, 3, true);
        for (int k = 0; k < 8; k++) {
            uint32_t a = (uint32_t)k * 4u;
            int x1 = 50 + kso_sin32(a) * 11 / 127;
            int y1 = 32 + kso_sin32(a + 8u) * 11 / 127;
            int x2 = 50 + kso_sin32(a) * 14 / 127;
            int y2 = 32 + kso_sin32(a + 8u) * 14 / 127;
            kso_line(c, x1, y1, x2, y2, true);
        }
    } else {
        kso_fill_circle(c, 50, 32, 8, true);
        kso_fill_circle(c, 50, 32, 7, false);
        kso_px(c, 50, 32, true);
    }
    kso_draw_text_centered(c, 50, 46, "LAMP", true);

    lv_top_band(c, "LEVER", on);

    kso_hline(c, 0, 119, 64, true);
    kso_draw_text(c, 2, 121, "KEYS", true);
    lv_draw_u32(c, 28, 121, s->left_presses + s->right_presses);
}

static void lv_right(kso_canvas_t *c, const kso_state_t *s) {
    int on = lv_on(s);

    kso_hline(c, 2, 106, 60, true); /* floor */

    /* Door frame. */
    kso_rect(c, 14, 22, 36, 82, true);

    if (on) {
        /* Open: doorway filled with light, panel swung edge-on to the left. */
        kso_fill_rect(c, 18, 26, 28, 74, true);
        kso_vline(c, 26, 26, 74, false);
        kso_vline(c, 34, 26, 74, false);
        kso_vline(c, 42, 26, 74, false);
        kso_fill_rect(c, 14, 24, 3, 78, true);
        kso_line(c, 20, 100, 12, 106, true);
        kso_line(c, 44, 100, 52, 106, true);
    } else {
        /* Shut: panel fills the frame with planks and a knob. */
        kso_rect(c, 16, 24, 32, 78, true);
        kso_rect(c, 20, 28, 24, 70, true);
        kso_vline(c, 28, 28, 70, true);
        kso_vline(c, 36, 28, 70, true);
        kso_fill_rect(c, 41, 62, 3, 3, true);
    }

    lv_top_band(c, "DOOR", on);

    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text_centered(c, 32, 116, on ? "OPEN" : "SHUT", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) lv_left(c, s);
    else lv_right(c, s);
}
