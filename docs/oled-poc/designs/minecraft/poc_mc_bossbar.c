// Animation: balanced
/*
 * PoC 971 — "Boss Bar"
 *
 * Left: a top boss-bar panel with the scrolling name 'ENDER DRAGON' and a
 * notched bar that drains as you type (each press = 1 damage, '-1' popups on
 * recent presses, bar flashes below 25%); below, a blocky dragon flies across
 * with flapping wings plus an HP readout.
 * Right: a hovering wither-skull icon while mini skull projectiles fly in on
 * hashed paths with trails; the border flashes when the boss is below 25%.
 *
 * Motion notes: damage popups rise on an ease-out curve and the bar border
 * flashes for one impact frame after each hit (follow-through); skull
 * projectiles sweep on eased paths along a half-sine arc instead of straight
 * lines; the hovering skull dips for one frame before each volley
 * (anticipation). The low-HP warnings (bar fill and border flash) are
 * Bayer-dithered density pulses (kmo_dither_px / kmo_fade_*_level) instead of
 * hard on/off blinks, so the alarm breathes rather than strobes.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define BB_MAX_HP 200

static uint32_t bb_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Original 16x16 blocky skull, row-major MSB-first. */
static const uint8_t BB_SKULL[32] = {
    0x00, 0x00, 0x1F, 0xF8, 0x3F, 0xFC, 0x7F, 0xFE,
    0x7F, 0xFE, 0xE6, 0x67, 0xE6, 0x67, 0x7F, 0xFE,
    0x7F, 0xFE, 0x3D, 0xBC, 0x38, 0x1C, 0x2D, 0xB4,
    0x3F, 0xFC, 0x1F, 0xF8, 0x00, 0x00, 0x00, 0x00
};

/* Remaining boss HP: drains one point per keypress, wrapping at max. */
static int bb_hp(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    return BB_MAX_HP - (int)(total % (uint32_t)BB_MAX_HP);
}

static void bb_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

static void bb_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t dt = now - s->last_press_ms;
    int hp = bb_hp(s);
    bool low = hp < BB_MAX_HP / 4;

    /* boss bar panel: name strip + notched health bar */
    kso_rect(c, 1, 3, 62, 24, true);
    kso_draw_marquee_centered(c, 3, 58, 5, "ENDER DRAGON", now, true);
    kso_hline(c, 2, 13, 60, true);
    kso_rect(c, 3, 16, 58, 9, true);
    int fill = 56 * hp / BB_MAX_HP;
    if (fill > 0) {
        if (low) {
            /* Low-HP alarm: Bayer-dithered density pulse on the fill
             * (1000 ms cycle) instead of a hard on/off blink. */
            uint32_t bt = now % 1000u;
            int lvl = bt < 500u ? kmo_fade_in_level(bt, 500u)
                                : kmo_fade_out_level(bt - 500u, 500u);
            for (int yy = 17; yy < 24; yy++) {
                for (int xx = 4; xx < 4 + fill; xx++) {
                    kmo_dither_px(c, xx, yy, lvl);
                }
            }
        } else {
            kso_fill_rect(c, 4, 17, fill, 7, true);
        }
    }
    for (int nx = 9; nx < 58; nx += 6) kso_vline(c, nx, 16, 9, false);

    /* impact frame: bar border flashes on the press that landed the hit
     * (follow-through) */
    if (dt < 100u) kso_rect(c, 2, 15, 60, 11, true);

    /* damage popup on a recent press: ease-out rise, fast then settling */
    if (dt < 600u) {
        int px = 8 + (int)(bb_hash(s->last_press_ms) % 48u);
        int py = 32 - kmo_ease_out(dt, 600u) * 5 / 1000;
        kso_draw_text(c, px, py, "-1", true);
    }

    /* blocky dragon crossing the sky, wings flapping */
    int dx = 74 - (int)((now / 70u) % 92u);
    int dy = 62 + kso_sin32(now / 9u) * 9 / 127;
    kso_px(c, dx - 1, dy + 2, true);
    kso_px(c, dx - 3, dy + 3, true);
    kso_px(c, dx - 5, dy + 3, true);
    kso_fill_rect(c, dx, dy, 13, 4, true);
    kso_fill_rect(c, dx + 13, dy - 2, 5, 5, true);
    kso_px(c, dx + 16, dy - 4, true);
    kso_px(c, dx + 15, dy, false);
    int flap = kso_sin32(now / 5u);
    if (flap >= 0) {
        kso_line(c, dx + 3, dy - 1, dx + 7, dy - 5 - flap / 32, true);
        kso_line(c, dx + 5, dy - 1, dx + 9, dy - 4 - flap / 40, true);
    } else {
        kso_line(c, dx + 3, dy + 4, dx + 7, dy + 7 - flap / 32, true);
        kso_line(c, dx + 5, dy + 4, dx + 9, dy + 6 - flap / 40, true);
    }

    /* HP readout */
    kso_draw_text(c, 2, 118, "HP", true);
    bb_draw_u32(c, 14, 118, (uint32_t)hp);
    kso_draw_text(c, 34, 118, "/200", true);
}

static void bb_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int hp = bb_hp(s);
    bool low = hp < BB_MAX_HP / 4;

    /* hovering wither-skull icon; dips for one frame before each volley
     * (anticipation) */
    uint32_t per0 = 2800u + (bb_hash(1u) & 7u) * 300u;
    int antic = (now % per0) >= per0 - 100u ? 2 : 0;
    int sy = 24 + antic + kso_sin32(now / 12u) * 3 / 127;
    kso_blit_mask(c, 24, sy, 16, 16, BB_SKULL, true);
    kso_draw_text_centered(c, 32, 48, "INCOMING", true);

    /* skull projectiles swoop right-to-left on eased paths along a
     * half-sine arc, with trails */
    for (uint32_t i = 0; i < 4u; i++) {
        uint32_t per = 2800u + (bb_hash(i * 3u + 1u) & 7u) * 300u;
        uint32_t t = (now + bb_hash(i * 5u) * 913u) % per;
        int prog = kmo_ease_in_out_long(t, per);
        int x = 66 - prog * 84 / 1000;
        int y = 60 + (int)(bb_hash(i * 7u) % 40u)
                - kso_sin32((uint32_t)(t * 16u / per)) * 10 / 127;
        kso_fill_rect(c, x, y, 7, 6, true);
        kso_px(c, x + 1, y + 2, false);
        kso_px(c, x + 5, y + 2, false);
        kso_px(c, x + 3, y + 4, false);
        kso_px(c, x + 8, y + 2, true);
        kso_px(c, x + 10, y + 3, true);
    }

    /* border pulse while the boss is low: Bayer-dithered perimeter fade
     * (1000 ms cycle) instead of a hard double-rect blink */
    if (low) {
        uint32_t bt = now % 1000u;
        int lvl = bt < 500u ? kmo_fade_in_level(bt, 500u)
                            : kmo_fade_out_level(bt - 500u, 500u);
        kmo_dither_hline(c, 0, 0, 64, lvl);
        kmo_dither_hline(c, 0, 127, 64, lvl);
        kmo_dither_hline(c, 1, 1, 62, lvl / 2);
        kmo_dither_hline(c, 1, 126, 62, lvl / 2);
        for (int y = 0; y < 128; y++) {
            kmo_dither_px(c, 0, y, lvl);
            kmo_dither_px(c, 63, y, lvl);
            kmo_dither_px(c, 1, y, lvl / 2);
            kmo_dither_px(c, 62, y, lvl / 2);
        }
    }

    kso_draw_text_centered(c, 32, 116, "WITHER", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) bb_render_left(c, s);
    else bb_render_right(c, s);
}
