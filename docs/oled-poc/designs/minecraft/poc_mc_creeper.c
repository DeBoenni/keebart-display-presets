// Animation: balanced
/*
 * PoC 940 — "Creeper Fuse"
 *
 * Left: a blocky creeper head looms over a grass line, breathing while idle;
 *       a keypress swells it (the hiss), then a white flash and hash-scattered
 *       smoke puffs; blast size scales with wpm.
 * Right: a TNT block with a flickering fuse spark; each keypress sends an
 *        expanding dashed blast ring across the panel; wpm readout at bottom.
 *
 * Motion: the hiss swell eases in (accelerating) after a one-frame
 *        counter-dip (anticipation); the flash ring pops with ease-out-back
 *        overshoot; smoke debris and both blast rings expand ease-out and
 *        settle (follow-through). All durations stay multiples of 100 ms.
 *        The smoke and blast-ring tails fade through the 4x4 Bayer matrix
 *        (kmo_dither_px / kmo_fade_out_level) instead of a binary dash
 *        pattern, so debris dissolves rather than popping off.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define CR_HISS_MS 700u
#define CR_FLASH_MS 950u
#define CR_BOOM_MS 2600u

static uint32_t cr_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static int cr_boom(const kso_state_t *s) {
    int b = (int)(s->wpm / 14u);
    if (b > 6) b = 6;
    return b;
}

static void cr_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* Filled blocky head with the face carved dark. */
static void cr_face(kso_canvas_t *c, int cx, int cy, int h) {
    kso_fill_rect(c, cx - h, cy - h, 2 * h, 2 * h, true);
    int e = h / 4 + 2;
    kso_fill_rect(c, cx - h + h / 3, cy - h / 2, e, e, false);
    kso_fill_rect(c, cx + h - h / 3 - e, cy - h / 2, e, e, false);
    kso_fill_rect(c, cx - 2, cy + h / 5, 5, h - h / 5, false);
    kso_fill_rect(c, cx - 2 - h / 3, cy + h / 2, h / 3, h - h / 2, false);
    kso_fill_rect(c, cx + 2, cy + h / 2, h / 3 + 1, h - h / 2, false);
}

static void cr_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    int boom = cr_boom(s);

    kso_hline(c, 0, 112, 64, true);
    for (int x = 2; x < 64; x += 9) {
        kso_px(c, x, 111, true);
        kso_px(c, x, 110, true);
    }
    for (uint32_t i = 0; i < 10u; i++) {
        int x = (int)(cr_hash(i * 3u + 1u) & 63u);
        int y = 6 + (int)(cr_hash(i * 3u + 2u) % 40u);
        kso_px(c, x, y, true);
    }

    int swell = 1 + (kso_sin32(s->now_ms / 160u) + 127) / 200;
    if (age < CR_HISS_MS) {
        /* anticipation: one-frame counter-dip, then an accelerating
           (ease-in) swell as the fuse burns down */
        if (age < 100u) swell -= 1;
        swell += kmo_ease_in(age, CR_HISS_MS) * 8 / 1000;
    }
    int h = 17 + swell;
    int cx = 32;
    int cy = 112 - h;

    if (age >= CR_HISS_MS && age < CR_FLASH_MS) {
        /* white flash: solid head plus a growing white ring */
        h = 27;
        cy = 112 - h;
        kso_fill_rect(c, cx - h, cy - h, 2 * h, 2 * h, true);
        /* ease-out-back: the ring overshoots, then settles (impact pop) */
        int grow = kmo_ease_out_back(age - CR_HISS_MS, CR_FLASH_MS - CR_HISS_MS) * 12 / 1000;
        kso_fill_circle(c, cx, cy, h + grow, true);
    } else if (age >= CR_FLASH_MS && age < CR_BOOM_MS) {
        /* aftermath: cracked outline, crater in the grass, smoke puffs */
        kso_rect(c, cx - h, cy - h, 2 * h, 2 * h, true);
        kso_line(c, cx - h / 2, cy - h / 2, cx + h / 4, cy + h / 4, true);
        kso_line(c, cx + h / 3, cy - h / 3, cx + h / 2, cy + h / 4, true);
        int cr = h / 2;
        if (cr < 6) cr = 6;
        kso_fill_circle(c, cx, 114, cr, false);
        uint32_t p = age - CR_FLASH_MS;
        /* ease-out-long: debris shoots out fast, then drifts and settles
           (follow-through trailing the flash) */
        int prog = kmo_ease_out_long(p, CR_BOOM_MS - CR_FLASH_MS);
        int count = 8 + boom * 2;
        for (int i = 0; i < count; i++) {
            uint32_t hh = cr_hash((uint32_t)i * 7u + 3u);
            int dx = (int)(hh & 31u) - 16;
            int dy = -((int)((hh >> 5) & 15u) + 4);
            int dist = prog * 275 / 1000;
            int px = cx + dx * dist / 40;
            int py = cy + dy * dist / 40 - prog * 41 / 1000;
            int r = 2 + prog * 5 / 1000;
            /* Bayer-dithered fade over the tail (was a binary dash-out). */
            int slvl = p > 900u
                ? kmo_fade_out_level(p - 900u, CR_BOOM_MS - CR_FLASH_MS - 900u)
                : 16;
            for (int a = 0; a < 16; a++) {
                int x = px + kso_sin32((uint32_t)a * 2u) * r / 127;
                int y = py + kso_sin32((uint32_t)a * 2u + 8u) * r / 127;
                kmo_dither_px(c, x, y, slvl);
            }
        }
    } else {
        cr_face(c, cx, cy, h);
    }
}

static void cr_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;

    /* blast ring on a recent keypress, Bayer-dithered as it fades */
    if (age < CR_BOOM_MS) {
        /* ease-out-long: the shockwave decelerates as it expands */
        int prog = kmo_ease_out_long(age, CR_BOOM_MS);
        int r = prog * 65 / 1000;
        /* density fades through the Bayer matrix over the tail instead of
           a binary dash pattern popping pixels off */
        int lvl = age > 1200u ? kmo_fade_out_level(age - 1200u, CR_BOOM_MS - 1200u) : 16;
        for (int a = 0; a < 32; a++) {
            int x = 32 + kso_sin32((uint32_t)a) * r / 127;
            int y = 58 + kso_sin32((uint32_t)a + 8u) * r / 127;
            kmo_dither_px(c, x, y, lvl);
        }
        int r2 = prog * 37 / 1000;
        for (int a = 0; a < 32; a += 2) {
            int x = 32 + kso_sin32((uint32_t)a) * r2 / 127;
            int y = 58 + kso_sin32((uint32_t)a + 8u) * r2 / 127;
            kmo_dither_px(c, x, y, lvl);
        }
    } else {
        /* idle pulse so the panel keeps breathing */
        int r = 8 + (kso_sin32(s->now_ms / 200u) + 127) / 32;
        for (int a = 0; a < 32; a++) {
            if ((a & 1) != ((int)(s->now_ms / 300u) & 1)) continue;
            int x = 32 + kso_sin32((uint32_t)a) * r / 127;
            int y = 58 + kso_sin32((uint32_t)a + 8u) * r / 127;
            kso_px(c, x, y, true);
        }
    }

    /* TNT block with band and label */
    int by = 88;
    kso_rect(c, 12, by, 40, 28, true);
    kso_hline(c, 12, by + 8, 40, true);
    kso_hline(c, 12, by + 19, 40, true);
    kso_draw_text_centered(c, 32, by + 11, "TNT", true);

    /* wiggling fuse */
    for (int i = 0; i <= 10; i++) {
        int fx = 32 + kso_sin32(s->now_ms / 120u + (uint32_t)i) * 2 / 127;
        kso_px(c, fx, by - 1 - i, true);
    }

    /* flickering spark at the fuse tip */
    uint32_t h = cr_hash(s->now_ms / 90u);
    int sx = 32 + kso_sin32(s->now_ms / 120u + 10u) * 2 / 127;
    int sy = by - 12;
    int sr = 1 + (int)(h & 3u);
    kso_hline(c, sx - sr, sy, 2 * sr + 1, true);
    kso_vline(c, sx, sy - sr, 2 * sr + 1, true);
    if ((h & 8u) != 0u) {
        kso_px(c, sx - sr - 1, sy, true);
        kso_px(c, sx + sr + 1, sy, true);
    }

    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 121, "WPM", true);
    cr_draw_u32(c, 26, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) cr_render_left(c, s);
    else cr_render_right(c, s);
}
