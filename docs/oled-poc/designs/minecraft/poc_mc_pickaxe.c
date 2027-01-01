// Animation: balanced
/*
 * PoC 950 — "Pickaxe Swing"
 * Left: a pickaxe pivots from a top mount and sweeps an arc whose angle comes
 * from time since the last keypress; the stone block below accumulates crack
 * stages per press until it shatters into rubble and flying chips.
 * Right: a durability bar draining with total presses, a percent readout, a
 * blinking LOW warning and a sparkle field.
 *
 * Motion: swing = 100 ms wind-up (anticipation) + ease-in strike + overshoot
 * settle (follow-through); impact star retimed to the strike landing; chips
 * drift on sine arcs; durability bar eases down after each press; periods
 * quantized to 100 ms frames. The sparkle fields twinkle and the LOW warning
 * breathes through the 4x4 Bayer matrix (kmo_dither_px / kmo_fade_*_level)
 * instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t pk_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static void pk_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

static void pk_sparkles(kso_canvas_t *c, const kso_state_t *s, uint32_t seed, int count,
                        int y0, int y1) {
    for (int i = 0; i < count; i++) {
        uint32_t h = pk_hash((uint32_t)i * 2u + seed);
        int x = 2 + (int)(h % 60u);
        int y = y0 + (int)((h >> 8) % (uint32_t)(y1 - y0));
        /* Bayer-dithered twinkle (was a hard on/off blink) */
        uint32_t tw = (s->now_ms / 100u + h) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
        kmo_dither_px(c, x + 1, y, lvl);
        kmo_dither_px(c, x, y + 1, lvl);
    }
}

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void pk_dither_text_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) kmo_dither_px(c, x + col, y + row, level);
            }
        }
    }
}

static void pk_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t delta = s->now_ms - s->last_press_ms;

    pk_sparkles(c, s, 5u, 12, 0, 84);
    kso_draw_text(c, 2, 0, "MINE", true);

    /* mount and pivot */
    kso_fill_rect(c, 28, 8, 8, 6, true);
    kso_px(c, 32, 15, true);

    /* swing angle: 100 ms wind-up (anticipation), 400 ms accelerating strike
       (ease-in), 200 ms overshoot settle (follow-through), rest at +30 */
    int a;
    if (delta < 100u) {
        a = 30 - 75 * kmo_ease_out(delta, 100u) / 1000;
    } else if (delta < 500u) {
        a = -45 + 90 * kmo_ease_in(delta - 100u, 400u) / 1000;
    } else if (delta < 700u) {
        a = 45 - 15 * kmo_ease_out_back(delta - 500u, 200u) / 1000;
    } else {
        a = 30;
    }
    a += kso_sin32(s->now_ms / 200u) * 3 / 127;
    uint32_t p = (uint32_t)((a * 32) / 360);
    int hx = kso_sin32(p);
    int hy = kso_sin32(p + 8u);
    int ex = 32 + hx * 70 / 127;
    int ey = 16 + hy * 70 / 127;
    kso_line(c, 32, 16, ex, ey, true);
    kso_line(c, 32, 17, ex, ey + 1, true);
    /* pick head across the handle tip */
    int hx0 = ex - hy * 9 / 127;
    int hy0 = ey + hx * 9 / 127;
    int hx1 = ex + hy * 9 / 127;
    int hy1 = ey - hx * 9 / 127;
    kso_line(c, hx0, hy0, hx1, hy1, true);
    kso_fill_circle(c, hx0, hy0, 1, true);
    kso_fill_circle(c, hx1, hy1, 1, true);

    /* block under the swing */
    int bx = 20, by = 88, bs = 24;
    int stage = (int)(total % 5u);
    kso_rect(c, bx, by, bs, bs, true);
    if (stage >= 4) {
        /* shattered: rubble plus flying chips */
        kso_fill_rect(c, bx + 1, by + 1, bs - 2, bs - 2, false);
        for (uint32_t i = 0; i < 8u; i++) {
            uint32_t h = pk_hash(i * 3u + 17u);
            kso_px(c, bx + 2 + (int)(h % 20u), by + 2 + (int)((h >> 7) % 20u), true);
        }
        for (uint32_t i = 0; i < 7u; i++) {
            uint32_t h = pk_hash(i * 9u + 31u);
            uint32_t tick = s->now_ms / 100u;
            uint32_t spd = 1u + (h % 2u);
            /* chips drift on a sine arc while they rise */
            int cxp = bx + 12 + (int)(h % 23u) - 11 + kso_sin32(tick + h) * 2 / 127;
            int cyp = by + 12 - (int)((tick * spd + (h >> 5)) % 26u);
            kso_px(c, cxp, cyp, true);
            kso_px(c, cxp + 1, cyp, true);
        }
    } else {
        for (uint32_t i = 0; i < 8u; i++) {
            uint32_t h = pk_hash(i * 5u + 23u);
            kso_px(c, bx + 2 + (int)(h % 20u), by + 2 + (int)((h >> 6) % 20u), true);
        }
        for (int i = 0; i <= stage; i++) {
            int j = (int)((s->now_ms / 100u + (uint32_t)i) % 2u);
            kso_line(c, bx + 12, by + 12, bx + 2 + i * 3 + j, by + 3, true);
            kso_line(c, bx + 12, by + 12, bx + 21, by + 4 + i * 3, true);
            kso_line(c, bx + 12, by + 12, bx + 4, by + 21 - j, true);
        }
    }

    /* impact star as the strike lands (contact ~300-500 ms after the press) */
    if (delta >= 300u && delta < 500u) {
        kso_line(c, bx + 4, by - 4, bx + 20, by - 12, true);
        kso_line(c, bx + 20, by - 4, bx + 4, by - 12, true);
        kso_px(c, bx + 12, by - 8, true);
    }

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "IRON PICKAXE MINING IRON PICKAXE MINING IRON PICKAXE", s->now_ms, true);
}

static void pk_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t delta = s->now_ms - s->last_press_ms;
    int dur = 100 - (int)(total % 100u);
    if (dur < 0) dur = 0;
    /* bar and readout ease down to the new value over 200 ms after a press */
    int shown = dur;
    if (total > 0u && delta < 200u) {
        int prev = 100 - (int)((total - 1u) % 100u);
        if (dur < prev) shown = prev + (dur - prev) * kmo_ease_out(delta, 200u) / 1000;
    }

    kso_draw_text_centered(c, 32, 2, "DURABILITY", true);
    kso_hline(c, 0, 10, 64, true);

    /* durability bar draining with presses */
    kso_rect(c, 4, 16, 56, 12, true);
    int fill = shown * 54 / 100;
    if (fill > 0) kso_fill_rect(c, 5, 17, fill, 10, true);

    kso_draw_text(c, 2, 34, "USE", true);
    pk_draw_u32(c, 26, 34, (uint32_t)shown);
    kso_draw_text(c, 46, 34, "%", true);

    if (dur < 30) {
        /* LOW warning breathes through the Bayer matrix (800 ms cycle)
           instead of a hard on/off blink. */
        uint32_t bt = s->now_ms % 800u;
        int lvl = bt < 400u ? kmo_fade_in_level(bt, 400u)
                            : kmo_fade_out_level(bt - 400u, 400u);
        pk_dither_text_centered(c, 32, 48, "LOW", lvl);
    }

    /* mini pickaxe icon */
    kso_line(c, 18, 60, 38, 76, true);
    kso_line(c, 32, 82, 44, 70, true);
    kso_fill_circle(c, 38, 76, 1, true);

    kso_draw_text(c, 2, 96, "WPM", true);
    pk_draw_u32(c, 26, 96, s->wpm);

    pk_sparkles(c, s, 13u, 10, 60, 110);

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "DURABILITY DRAINS PER SWING DURABILITY DRAINS PER SWING", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) pk_render_left(c, s);
    else pk_render_right(c, s);
}
