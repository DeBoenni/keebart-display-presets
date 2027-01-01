// Animation: balanced
/*
 * PoC 969 — "Fishing"
 *
 * Left: a rod from the bottom-right casts a bobber onto a wavy water line; a
 * keypress sends the bobber along an arc, then it bobs; a hashed tug shows a
 * blinking '!' and a keypress during the tug window catches a fish (spark
 * burst + rising fish popup).
 * Right: close-up water with drifting clouds, layered wave lines, expanding
 * ripple rings from hashed splash points and an occasional jumping fish.
 *
 * Motion notes: the cast launches after a 100 ms anticipation counter-dip and
 * rides an eased half-sine arc (fast launch, gentle landing); the tug dip
 * eases in and settles one frame after release (follow-through); catch sparks
 * expand and the fish popup rises on ease-out curves; ripple rings expand
 * with ease-out (overflow-safe long variant on the right). The tug '!' alert,
 * catch sparks and all ripple/plip rings fade through the 4x4 Bayer matrix
 * (kmo_dither_px / kmo_fade_*_level) instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define FI_CAST_MS 1300u
#define FI_TUG_PERIOD 4200u
#define FI_TUG_LEN 650u
#define FI_CATCH_MS 1500u

static uint32_t fi_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Original 16x8 fish silhouette, row-major MSB-first. */
static const uint8_t FI_FISH[16] = {
    0x00, 0x06, 0x30, 0x0E, 0x78, 0x3E, 0xFF, 0xFC,
    0x7F, 0xFA, 0x3F, 0xF0, 0x1F, 0xE0, 0x00, 0x00
};

/* Gentle water surface: 2px sine swell drifting with time. */
static int fi_wave_y(int x, uint32_t now, int base) {
    return base + kso_sin32((uint32_t)x * 2u + now / 22u) * 2 / 127;
}

static void fi_water_line(kso_canvas_t *c, uint32_t now, int base, int gaps) {
    for (int x = 0; x < 64; x++) {
        if (gaps > 0 && (x + base) % gaps == 0) continue;
        kso_px(c, x, fi_wave_y(x, now, base), true);
    }
}

static void fi_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t dt = now - s->last_press_ms;
    int water = 88;
    int tip_x = 46;
    int tip_y = 54;

    /* sun + one drifting cloud */
    kso_fill_circle(c, 12, 16, 5, true);
    kso_px(c, 12, 8, true);
    kso_px(c, 12, 24, true);
    kso_px(c, 4, 16, true);
    kso_px(c, 20, 16, true);
    int clx = (int)((now / 80u) % 90u) - 13;
    kso_fill_rect(c, clx, 12, 16, 3, true);
    kso_fill_rect(c, clx + 4, 10, 9, 2, true);

    /* water: surface + sparse deeper wave dashes */
    fi_water_line(c, now, water, 0);
    for (int r = 1; r <= 3; r++) {
        fi_water_line(c, now + (uint32_t)r * 500u, water + r * 10, 4);
    }

    /* rod: handle + rod to the tip */
    kso_line(c, 63, 127, 57, 98, true);
    kso_line(c, 57, 98, tip_x, tip_y, true);

    /* bobber position: cast arc after a press, otherwise resting bob */
    int rest_x = 14 + (int)(fi_hash(s->left_presses + s->right_presses) % 22u);
    int rest_y = fi_wave_y(rest_x, now, water);
    int bx;
    int by;
    if (dt < 100u) {
        /* anticipation: one-frame counter-dip at the tip before launch */
        bx = tip_x;
        by = tip_y + 3;
    } else if (dt < FI_CAST_MS) {
        /* eased cast: fast launch, gentle landing; the half-sine arc rides
         * the eased progress so the bobber keeps a curved path */
        int prog = kmo_ease_out(dt, FI_CAST_MS);
        bx = tip_x + (rest_x - tip_x) * prog / 1000;
        by = tip_y + (rest_y - tip_y) * prog / 1000
             - kso_sin32((uint32_t)(prog * 16 / 1000)) * 26 / 127;
    } else {
        bx = rest_x;
        by = rest_y + kso_sin32(now / 12u) * 2 / 127;
    }

    /* hashed tug: blinking '!' and a dipped bobber */
    uint32_t tug_cycle = now / FI_TUG_PERIOD;
    uint32_t tug_pos = now % FI_TUG_PERIOD;
    bool tug = tug_pos < FI_TUG_LEN && (fi_hash(tug_cycle) & 1u) != 0u;
    if (dt >= FI_CAST_MS) {
        if (tug) {
            /* eased dip into the tug */
            by += 1 + kmo_ease_out(tug_pos, 200u) * 2 / 1000;
        } else if (tug_pos >= FI_TUG_LEN && tug_pos < FI_TUG_LEN + 100u
                   && (fi_hash(tug_cycle) & 1u) != 0u) {
            /* follow-through: one-frame settle after the tug releases */
            by += 1;
        }
    }

    /* line + bobber */
    kso_line(c, tip_x, tip_y, bx, by - 4, true);
    kso_fill_circle(c, bx, by, 2, true);
    kso_px(c, bx, by - 3, true);
    kso_px(c, bx, by - 4, true);

    if (tug && dt >= FI_CAST_MS) {
        /* '!' alert pulses through the Bayer matrix (600 ms cycle) instead
           of a hard on/off blink */
        uint32_t bt = now % 600u;
        int lvl = bt < 300u ? kmo_fade_in_level(bt, 300u)
                            : kmo_fade_out_level(bt - 300u, 300u);
        const uint8_t *cols = KSO_FONT_5X7['!' - 32];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kmo_dither_px(c, bx - 2 + col, by - 16 + row, lvl);
                }
            }
        }
    }

    /* catch: press inside the active tug window -> spark + fish popup */
    uint32_t win_start = tug_cycle * FI_TUG_PERIOD;
    bool press_in_window = s->last_press_ms >= win_start && s->last_press_ms < win_start + FI_TUG_LEN;
    if (tug && press_in_window && dt < FI_CATCH_MS) {
        /* spark burst expands fast then settles (ease-out follow-through);
           sparks dissolve through the Bayer matrix over the final 400 ms */
        int rad = 2 + kmo_ease_out(dt, 600u) * 6 / 1000;
        int lvl = dt > FI_CATCH_MS - 400u
            ? kmo_fade_out_level(dt - (FI_CATCH_MS - 400u), 400u)
            : 16;
        for (uint32_t k = 0; k < 8u; k++) {
            uint32_t ph = k * 4u + dt / 60u;
            int sx = bx + kso_sin32(ph) * rad / 127;
            int sy = by - 6 + kso_sin32(ph + 8u) * rad / 127;
            kmo_dither_px(c, sx, sy, lvl);
            kmo_dither_px(c, sx + 1, sy, lvl);
        }
        /* fish popup rises with ease-out and holds */
        int rise = kmo_ease_out(dt, FI_CATCH_MS) * 6 / 1000;
        kso_blit_mask(c, bx - 8, by - 14 - rise, 16, 8, FI_FISH, true);
        kso_fill_rect(c, 0, 4, 46, 11, false);
        kso_rect(c, 1, 5, 44, 9, true);
        kso_draw_text(c, 4, 7, "CAUGHT!", true);
    }

    /* resting plip rings every ~1.2 s, expanding with ease-out; each ring
       fades through the Bayer matrix over the last 300 ms of its cycle */
    if (dt >= FI_CAST_MS && !tug) {
        uint32_t cyc = now % 1200u;
        int rp = kmo_ease_out(cyc, 1200u) * 5 / 1000;
        if (rp >= 1) {
            int lvl = cyc > 900u ? kmo_fade_out_level(cyc - 900u, 300u) : 16;
            for (uint32_t k = 0; k < 12u; k++) {
                uint32_t ph = k * 32u / 12u;
                int x = bx + kso_sin32(ph) * rp / 127 * 4;
                int y = by + 2 + kso_sin32(ph + 8u) * rp / 127;
                kmo_dither_px(c, x, y, lvl);
            }
        }
    }
}

static void fi_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int surf = 44;

    /* sky clouds */
    for (uint32_t i = 0; i < 2u; i++) {
        int x = (int)((now / 70u + i * 50u) % 90u) - 13;
        int y = 8 + (int)(fi_hash(i * 9u) % 12u);
        kso_fill_rect(c, x, y, 15, 3, true);
        kso_fill_rect(c, x + 4, y - 2, 8, 2, true);
    }

    /* close-up water: surface + layered wave dashes */
    fi_water_line(c, now, surf, 0);
    for (int r = 1; r <= 12; r++) {
        int y0 = surf + 5 + r * 6;
        if (y0 > 126) break;
        fi_water_line(c, now + (uint32_t)r * 370u, y0, 3);
    }

    /* ripple rings from hashed splash points, expanding with ease-out;
       each ring fades through the Bayer matrix over its final 400 ms */
    for (uint32_t i = 0; i < 3u; i++) {
        int cx = 8 + (int)(fi_hash(i * 3u + 1u) % 48u);
        int cy = surf + 8 + (int)(fi_hash(i * 3u + 2u) % 58u);
        uint32_t per = 2600u + (fi_hash(i * 7u) & 7u) * 200u;
        uint32_t u = now % per;
        int r = kmo_ease_out_long(u, per) * 18 / 1000;
        int lvl = u > per - 400u ? kmo_fade_out_level(u - (per - 400u), 400u) : 16;
        for (int rr = r; rr >= r * 2 / 3; rr -= 2) {
            if (rr < 2) break;
            for (uint32_t k = 0; k < 16u; k++) {
                uint32_t ph = k * 2u;
                int x = cx + kso_sin32(ph) * rr / 127;
                int y = cy + kso_sin32(ph + 8u) * rr / 127;
                kmo_dither_px(c, x, y, lvl);
            }
        }
    }

    /* occasional jumping fish */
    uint32_t jp = now % 7000u;
    if (jp < 1100u) {
        int fx = 20 + (int)(fi_hash(now / 7000u) % 24u);
        int fy = surf - 4 - kso_sin32(jp / 34u) * 24 / 127;
        kso_blit_mask(c, fx, fy, 16, 8, FI_FISH, false);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) fi_render_left(c, s);
    else fi_render_right(c, s);
}
