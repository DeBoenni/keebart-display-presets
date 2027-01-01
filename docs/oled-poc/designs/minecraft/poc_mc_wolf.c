// Animation: balanced
/*
 * PoC 947 — "Good Wolf" (OLED 64x128, Sofle Choc Pro).
 *
 * Left:  side-view wolf that sits when idle and stands with a wagging tail
 *        on recent typing; once the press count tames it, hearts float up.
 * Right: front-view wolf face whose ears perk up while typing is recent and
 *        whose eyes blink on a slow cycle.
 *
 * Motion pass (kso_motion.h): the ears perk up with an ease-out-back pop and
 * relax with ease-in-out instead of snapping and decaying linearly; the head
 * does a crouch-pop on fresh presses and a settle dip when the wolf sits
 * down (anticipation + follow-through); hearts rise on eased arcs with a
 * sine sway and fade in/out through the 4x4 Bayer matrix (kmo_dither_px /
 * kmo_fade_*_level) at the ends of their rise; the blink is now a quick
 * 200 ms blink every 3 s instead of a slow toggle. Wag periods are
 * quantized to 100 ms frames.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* 7x6 heart, row-major MSB-first. */
static const uint8_t WF_HEART[6] = {
    0x66, 0x7F, 0x7F, 0x3E, 0x1C, 0x08
};

static void wf_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void wf_panel_top(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name[0] ? s->layer_name : "BASE",
                              s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void wf_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;
    int a = 0;
    if (delta < 2000u) a = (int)((2000u - delta) * 100u / 2000u);
    uint32_t total = s->left_presses + s->right_presses;
    int tamed = total >= 30u ? 1 : 0;
    int hx;
    int hy;

    /* head follow-through: crouch-pop on a fresh press, settle dip on sitting */
    int head_dy = 0;
    if (delta < 200u) {
        head_dy = 3 - 3 * kmo_ease_out_back(delta, 200u) / 1000;
    } else if (delta >= 1100u && delta < 1300u) {
        head_dy = 2 - 2 * kmo_ease_out(delta - 1100u, 200u) / 1000;
    }

    kso_hline(c, 0, 100, 64, true);

    if (a >= 50) {
        /* standing: level back, four legs, wagging tail */
        hx = 16;
        hy = 50;
        kso_line(c, 24, 64, 50, 64, true);
        kso_line(c, 24, 76, 50, 76, true);
        kso_vline(c, 24, 64, 13, true);
        kso_vline(c, 50, 64, 13, true);
        kso_vline(c, 27, 60, 5, true);
        for (int i = 0; i < 4; i++) {
            int lx = 27 + i * 7;
            kso_vline(c, lx, 76, 24, true);
            kso_hline(c, lx - 1, 100, 3, true);
        }
        int wag = kso_sin32(s->now_ms / 100u) * 3 / 127;
        kso_line(c, 50, 66, 58 + wag, 61 + wag, true);
        kso_px(c, 59 + wag, 60 + wag, true);
    } else {
        /* sitting: haunch blob, upright chest, curled tail */
        hx = 24;
        hy = 56;
        kso_fill_circle(c, 42, 88, 11, true);
        kso_line(c, 38, 80, 30, 64, true);
        kso_vline(c, 30, 66, 14, true);
        kso_vline(c, 34, 80, 20, true);
        kso_hline(c, 33, 100, 4, true);
        int wag = kso_sin32(s->now_ms / 200u) * 2 / 127;
        kso_line(c, 50, 92, 56 + wag, 94, true);
        kso_px(c, 57 + wag, 95, true);
    }

    /* head, snout, eye, ears shared by both poses (with follow-through offset) */
    int hy2 = hy + head_dy;
    kso_fill_rect(c, hx, hy2, 13, 11, true);
    kso_fill_rect(c, hx - 4, hy2 + 7, 5, 5, true);
    kso_px(c, hx - 4, hy2 + 9, false);
    kso_px(c, hx + 5, hy2 + 5, false);
    kso_line(c, hx + 2, hy2, hx + 1, hy2 - 7, true);
    kso_line(c, hx + 9, hy2, hx + 10, hy2 - 7, true);
    if (tamed != 0) kso_rect(c, hx + 2, hy2 + 12, 9, 3, true);

    /* tamed and freshly typed: hearts rise on eased arcs with a sine sway,
     * staggered 600 ms apart */
    if (tamed != 0 && delta < 3000u) {
        for (int j = 0; j < 2; j++) {
            uint32_t age = (delta + (uint32_t)j * 600u) % 1400u;
            int hxx = 30 + j * 10 + kso_sin32(age / 44u + (uint32_t)j * 16u) * 2 / 127;
            int hyy;
            if (age < 900u) {
                hyy = 44 - 14 * kmo_ease_in_out(age, 900u) / 1000;
            } else {
                hyy = 30 - 10 * kmo_ease_in(age - 900u, 500u) / 1000;
            }
            /* heart fades in/out through the Bayer matrix at the ends of
               its rise instead of popping at the wrap */
            int lvl = age < 100u ? kmo_fade_in_level(age, 100u)
                    : age > 1300u ? kmo_fade_out_level(age - 1300u, 100u)
                    : 16;
            for (int r = 0; r < 6; r++) {
                for (int b = 0; b < 7; b++) {
                    if (WF_HEART[r] & (uint8_t)(0x80u >> b)) {
                        kmo_dither_px(c, hxx + b, hyy + r, lvl);
                    }
                }
            }
        }
    }

    wf_panel_top(c, s, "WOLF");
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    wf_draw_u32(c, 26, 112, s->wpm);
    kso_draw_text(c, 2, 121, "HITS", true);
    wf_draw_u32(c, 30, 121, total);
}

static void wf_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;
    /* ears perk with an ease-out-back pop, then relax with ease-in-out */
    int perk;
    if (delta < 300u) {
        perk = 4 * kmo_ease_out_back(delta, 300u) / 1000;
    } else if (delta < 1500u) {
        perk = 4 - 4 * kmo_ease_in_out(delta - 300u, 1200u) / 1000;
    } else {
        perk = 0;
    }
    int et = 36 - perk;
    uint32_t total = s->left_presses + s->right_presses;
    int tamed = total >= 30u ? 1 : 0;

    kso_hline(c, 0, 100, 64, true);

    /* shoulders and chest */
    kso_line(c, 20, 64, 15, 82, true);
    kso_line(c, 44, 64, 49, 82, true);
    kso_hline(c, 15, 82, 34, true);

    /* head */
    kso_fill_rect(c, 20, 46, 24, 18, true);

    /* ears perk higher while typing is recent */
    kso_line(c, 22, 46, 20, et, true);
    kso_line(c, 26, 46, 27, et - 1, true);
    kso_line(c, 42, 46, 44, et, true);
    kso_line(c, 38, 46, 37, et - 1, true);
    kso_px(c, 21, et + 2, true);
    kso_px(c, 43, et + 2, true);

    /* eyes: quick 200 ms blink every 3 s */
    if ((s->now_ms % 3000u) < 200u) {
        kso_hline(c, 26, 55, 2, false);
        kso_hline(c, 36, 55, 2, false);
    } else {
        kso_fill_rect(c, 26, 54, 2, 2, false);
        kso_fill_rect(c, 36, 54, 2, 2, false);
    }

    /* muzzle with nose and mouth */
    kso_fill_rect(c, 28, 60, 8, 6, false);
    kso_fill_rect(c, 30, 61, 4, 2, true);
    kso_vline(c, 32, 63, 3, false);

    wf_panel_top(c, s, "WOLF");
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, tamed != 0 ? "TAMED" : "WILD", true);
    kso_draw_text(c, 2, 121, "WPM", true);
    wf_draw_u32(c, 26, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) wf_render_left(c, s);
    else wf_render_right(c, s);
}
