// Animation: balanced
/*
 * PoC 946 — "Hmm, Trade?" (OLED 64x128, Sofle Choc Pro).
 *
 * Left:  a robed villager; on each keypress an emerald pops above its head
 *        with a trade arrow into a "Hmm" speech bubble while the press is fresh.
 * Right: the trade UI — offer box, scrolling arrow, result box — plus a
 *        reputation bar driven by the total keypress count.
 *
 * Motion pass (kso_motion.h): the emerald pops in with ease-out-back and
 * shrinks away with ease-in; the trade arrow wipes in (ease-out) 100 ms
 * after the emerald and the "Hmm" bubble slides in 200 ms after, both
 * retracting with ease-in at the end of the press window — a staggered
 * entrance and exit instead of everything appearing on one frame. The
 * reputation bar eases toward its new fill on each press. Scroll and mote
 * periods are quantized to 100 ms frames. The result-box sparkle and the
 * drifting motes fade through the 4x4 Bayer matrix (kmo_dither_px /
 * kmo_fade_*_level) instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static void vl_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

static void vl_panel_top(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name[0] ? s->layer_name : "BASE",
                              s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void vl_panel_bottom(kso_canvas_t *c, const kso_state_t *s) {
    kso_fill_rect(c, 0, 108, 64, 20, false);
    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    vl_draw_u32(c, 26, 112, s->wpm);
    kso_draw_text(c, 2, 121, "HITS", true);
    vl_draw_u32(c, 30, 121, s->left_presses + s->right_presses);
}

/* Original blocky villager: big nose, unibrow, robe trapezoid with a belt. */
static void vl_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;
    int active = delta < 1200u ? 1 : 0;

    for (int y = 52; y <= 100; y++) {
        int half = 9 + (y - 52) * 13 / 48;
        kso_hline(c, 32 - half, y, half * 2, true);
    }
    kso_hline(c, 19, 74, 26, false);
    kso_px(c, 31, 74, true);
    kso_px(c, 32, 74, true);

    kso_fill_rect(c, 24, 34, 16, 18, true);
    kso_hline(c, 27, 40, 10, false);
    kso_fill_rect(c, 28, 42, 2, 2, false);
    kso_fill_rect(c, 34, 42, 2, 2, false);
    kso_rect(c, 30, 44, 4, 6, false);
    kso_hline(c, 29, 49, 6, false);

    /* on a fresh keypress: emerald pop, then a staggered arrow wipe and
     * bubble slide-in; everything retracts before the press window ends */
    if (active != 0) {
        /* emerald: ease-out-back pop-in, hold, ease-in shrink-out */
        int grow = kmo_ease_out_back(delta, 300u);
        int shrink = 1000;
        if (delta >= 900u) shrink = 1000 - kmo_ease_in(delta - 900u, 300u);
        int h = 4 * grow / 1000;
        h = h * shrink / 1000;
        if (h >= 1) {
            int ey = 28 - 2 * grow / 1000;
            for (int i = -h; i <= h; i++) {
                int w = h - (i < 0 ? -i : i);
                kso_hline(c, 24 - w, ey + i, w * 2 + 1, true);
            }
        }

        /* arrow: wipes in 100 ms after the emerald, retracts at the end */
        if (delta >= 100u) {
            int aw;
            if (delta < 300u) {
                aw = 10 * kmo_ease_out(delta - 100u, 200u) / 1000;
            } else if (delta < 1000u) {
                aw = 10;
            } else {
                aw = 10 - 10 * kmo_ease_in(delta - 1000u, 200u) / 1000;
            }
            if (aw > 0) {
                kso_line(c, 30, 26, 30 + aw, 26, true);
                if (aw >= 9) {
                    kso_px(c, 31 + aw, 25, true);
                    kso_px(c, 31 + aw, 27, true);
                }
            }
        }

        /* bubble: slides in from the right 200 ms in, slides out at the end */
        if (delta >= 200u) {
            int off;
            if (delta < 400u) {
                off = 8 - 8 * kmo_ease_out(delta - 200u, 200u) / 1000;
            } else if (delta < 1000u) {
                off = 0;
            } else {
                off = 8 * kmo_ease_in(delta - 1000u, 200u) / 1000;
            }
            kso_round_rect(c, 43 + off, 22, 20, 13, 4, true);
            kso_draw_text(c, 44 + off, 25, "Hmm", true);
            kso_px(c, 45 + off, 35, true);
            kso_px(c, 44 + off, 37, true);
        }
    }

    vl_panel_top(c, s, "VILLAGER");
    vl_panel_bottom(c, s);
}

/* Trade UI: offer -> animated arrow -> result, plus reputation bar. */
static void vl_render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_rect(c, 3, 22, 58, 66, true);
    kso_draw_text_centered(c, 32, 26, "TRADE", true);

    /* offer box with wheat stalks */
    kso_rect(c, 8, 40, 18, 18, true);
    kso_vline(c, 13, 47, 7, true);
    kso_px(c, 12, 48, true);
    kso_px(c, 14, 48, true);
    kso_vline(c, 17, 45, 9, true);
    kso_px(c, 16, 46, true);
    kso_px(c, 18, 46, true);
    kso_draw_text_centered(c, 17, 60, "2W", true);

    /* scrolling arrow dashes */
    int off = (int)((s->now_ms / 200u) & 1u);
    for (int x = 28 + off; x <= 40; x += 2) kso_px(c, x, 49, true);
    kso_px(c, 42, 48, true);
    kso_px(c, 42, 50, true);

    /* result box with a bobbing emerald diamond */
    kso_rect(c, 44, 40, 14, 18, true);
    int dy = kso_sin32(s->now_ms / 200u) / 64;
    for (int i = -3; i <= 3; i++) {
        int w = 3 - (i < 0 ? -i : i);
        kso_hline(c, 51 - w, 49 + i + dy, w * 2 + 1, true);
    }
    kso_draw_text_centered(c, 51, 60, "1E", true);
    /* result-box sparkle breathes through the Bayer matrix (800 ms cycle)
       instead of a hard on/off blink */
    uint32_t sbt = s->now_ms % 800u;
    int slvl = sbt < 400u ? kmo_fade_in_level(sbt, 400u)
                          : kmo_fade_out_level(sbt - 400u, 400u);
    kmo_dither_px(c, 55, 43, slvl);

    /* sparkle motes drift up along the bottom of the panel, dissolving
       through the Bayer matrix as they rise */
    for (int i = 0; i < 6; i++) {
        uint32_t t = s->now_ms / 200u + (uint32_t)i * 11u;
        int mlvl = (int)((18u - (t % 18u)) * 16u / 18u);
        kmo_dither_px(c, 6 + (int)(t % 50u), 84 - (int)(t % 18u), mlvl);
    }

    /* reputation bar from total presses; eases to the new fill on each press */
    kso_draw_text(c, 4, 98, "REP", true);
    kso_rect(c, 4, 108, 56, 9, true);
    uint32_t rep = s->left_presses + s->right_presses;
    int fill = (int)(rep % 55u);
    uint32_t delta = s->now_ms - s->last_press_ms;
    if (rep > 0u && delta < 300u) {
        int prev = (int)((rep - 1u) % 55u);
        if (fill > prev) fill = prev + (fill - prev) * kmo_ease_out(delta, 300u) / 1000;
    }
    if (fill > 0) kso_fill_rect(c, 5, 109, fill, 7, true);
    kso_draw_text(c, 4, 120, "HITS", true);
    vl_draw_u32(c, 30, 120, rep);

    vl_panel_top(c, s, "TRADE");
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) vl_render_left(c, s);
    else vl_render_right(c, s);
}
