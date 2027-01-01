// Animation: balanced
/*
 * PoC 945 — "Pig Pen Pals" (OLED 64x128, Sofle Choc Pro).
 *
 * Left:  a pig with a square snout and a wagging curly tail; each keypress
 *        feeds it and floating hearts rise while the press is fresh.
 * Right: a sheep whose wool bobs in bumps, beside a chicken pecking on a
 *        fast two-frame cycle.
 *
 * Motion pass (kso_motion.h): floating hearts now rise on an ease-in-out
 * arc, sway on a sine curve, and accelerate away (ease-in) before wrapping,
 * keeping their 500 ms stagger; each heart also fades in and out through the
 * 4x4 Bayer matrix (kmo_dither_px / kmo_fade_*_level) at the ends of its
 * rise instead of popping at the wrap. The chicken peck runs a 600 ms cycle
 * with an anticipation lift, an ease-in strike, a ground hold, and an
 * ease-out return. Tail-wag and wool-ripple periods are quantized to 100 ms
 * frames.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* 7x6 heart, row-major MSB-first. */
static const uint8_t PG_HEART[6] = {
    0x66, 0x7F, 0x7F, 0x3E, 0x1C, 0x08
};

static void pg_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

static void pg_panel_top(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name[0] ? s->layer_name : "BASE",
                              s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void pg_panel_bottom(kso_canvas_t *c, const kso_state_t *s) {
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    pg_draw_u32(c, 26, 112, s->wpm);
    kso_draw_text(c, 2, 121, "HITS", true);
    pg_draw_u32(c, 30, 121, s->left_presses + s->right_presses);
}

static void pg_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;
    int wag = (s->now_ms / 200u) & 1u;

    kso_hline(c, 0, 100, 64, true);

    /* legs */
    kso_fill_rect(c, 22, 90, 4, 10, true);
    kso_fill_rect(c, 30, 90, 4, 10, true);
    kso_fill_rect(c, 38, 90, 4, 10, true);
    kso_fill_rect(c, 45, 90, 4, 10, true);

    /* body */
    kso_fill_round_rect(c, 18, 66, 32, 26, 8, true);

    /* square snout on the left with nostrils, eye, ears */
    kso_fill_rect(c, 12, 76, 7, 8, true);
    kso_px(c, 14, 79, false);
    kso_px(c, 16, 79, false);
    kso_fill_rect(c, 24, 72, 2, 2, false);
    kso_line(c, 24, 66, 26, 61, true);
    kso_line(c, 28, 66, 31, 62, true);

    /* curly tail wags between two frames */
    if (wag != 0) {
        kso_px(c, 51, 72, true);
        kso_px(c, 52, 71, true);
        kso_px(c, 53, 73, true);
    } else {
        kso_px(c, 51, 74, true);
        kso_px(c, 52, 75, true);
        kso_px(c, 53, 73, true);
    }

    /* feeding: hearts float up while the keypress is fresh; each heart rises
     * on an ease-in-out arc, sways on a sine, and accelerates away (ease-in)
     * before wrapping — staggered 500 ms apart */
    if (delta < 2200u) {
        int count = 1;
        if (delta < 1400u) count = 2;
        if (delta < 700u) count = 3;
        for (int j = 0; j < count; j++) {
            uint32_t age = (delta + (uint32_t)j * 500u) % 1100u;
            int hx = 28 + j * 9 + kso_sin32(age / 34u + (uint32_t)j * 11u) * 2 / 127;
            int hy;
            if (age < 700u) {
                hy = 60 - 16 * kmo_ease_in_out(age, 700u) / 1000;
            } else {
                hy = 44 - 14 * kmo_ease_in(age - 700u, 400u) / 1000;
            }
            /* heart fades in/out through the Bayer matrix at the ends of
               its rise instead of popping at the wrap */
            int lvl = age < 100u ? kmo_fade_in_level(age, 100u)
                    : age > 1000u ? kmo_fade_out_level(age - 1000u, 100u)
                    : 16;
            for (int r = 0; r < 6; r++) {
                for (int b = 0; b < 7; b++) {
                    if (PG_HEART[r] & (uint8_t)(0x80u >> b)) {
                        kmo_dither_px(c, hx + b, hy + r, lvl);
                    }
                }
            }
        }
    }

    pg_panel_top(c, s, "PIG");
    pg_panel_bottom(c, s);
}

static void pg_render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_hline(c, 0, 100, 64, true);

    /* sheep legs */
    kso_fill_rect(c, 12, 88, 4, 12, true);
    kso_fill_rect(c, 20, 88, 4, 12, true);
    kso_fill_rect(c, 28, 88, 4, 12, true);

    /* wool body with a bumpy bobbing top edge */
    for (int x = 8; x <= 33; x++) {
        int top = 68 + kso_sin32(s->now_ms / 100u + (uint32_t)x * 2u) * 3 / 127;
        kso_vline(c, x, top, 91 - top, true);
    }
    /* sheep face and ear */
    kso_fill_rect(c, 32, 74, 8, 10, true);
    kso_px(c, 36, 78, false);
    kso_px(c, 38, 81, false);
    kso_line(c, 32, 78, 29, 76, true);

    /* chicken pecking: 600 ms cycle — rest, anticipation lift, ease-in
     * strike, ground hold, ease-out return */
    uint32_t pt = s->now_ms % 600u;
    int head_y;
    if (pt < 100u) {
        head_y = 76;
    } else if (pt < 200u) {
        head_y = 76 - 2 * kmo_ease_out(pt - 100u, 100u) / 1000;
    } else if (pt < 300u) {
        head_y = 74 + 6 * kmo_ease_in(pt - 200u, 100u) / 1000;
    } else if (pt < 400u) {
        head_y = 80;
    } else {
        head_y = 80 - 4 * kmo_ease_out(pt - 400u, 200u) / 1000;
    }
    kso_line(c, 44, 86, 40, 82, true);
    kso_line(c, 44, 89, 40, 87, true);
    kso_fill_round_rect(c, 44, 84, 16, 12, 5, true);
    kso_fill_circle(c, 57, head_y, 3, true);
    kso_px(c, 61, head_y + 1, true);
    kso_px(c, 56, head_y - 4, true);
    kso_px(c, 58, head_y - 1, false);
    kso_vline(c, 48, 96, 5, true);
    kso_vline(c, 54, 96, 5, true);

    pg_panel_top(c, s, "FARM");
    pg_panel_bottom(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) pg_render_left(c, s);
    else pg_render_right(c, s);
}
