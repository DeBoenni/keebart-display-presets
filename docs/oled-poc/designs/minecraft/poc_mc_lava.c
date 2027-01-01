// Animation: always
/*
 * PoC 957 — "Lava Pool"
 *
 * Always mode: 10 fps while awake. Stateless; the burn clock runs faster as
 * wpm climbs, so a typing burst makes the lava visibly rage.
 *
 * Left:  a lava pool between sloped netherrack banks: the surface wobbles,
 *        dark bubbles rise and pop into rings at the crust, and hash-driven
 *        glow flicker runs through the pool.
 * Right: a magma block with shimmering glowing cracks plus rising heat
 *        pixels, and a WPM readout in the bottom strip.
 *
 * Motion (kso_motion.h): bubbles rise with ease-in buoyancy, hold a
 *        one-frame anticipation dip before popping, and the pop ring bursts
 *        with ease-out while a one-frame splash trails it (follow-through);
 *        magma heat pixels accelerate upward (ease-in) on a sine arc instead
 *        of a straight line. The pop rings and heat pixels fade through the
 *        4x4 Bayer matrix (kmo_dither_px / kmo_fade_*_level) at the ends of
 *        their cycles instead of popping on and off.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t lv_hash(uint32_t a) {
    return (a * 2654435761u + 97u) >> 24;
}

static uint32_t lv_hash2(uint32_t a, uint32_t b) {
    uint32_t h = (a * 2654435761u) ^ (b * 40503u) ^ 0x9e3779b9u;
    h ^= h >> 15;
    h *= 2246822519u;
    return h >> 24;
}

/* Burn clock: advances (1 + wpm/64)x real time, wrap-safe via 64-bit math. */
static uint32_t lv_time(const kso_state_t *s) {
    return s->now_ms + (uint32_t)(((uint64_t)s->now_ms * s->wpm) >> 6);
}

static int lv_surface_y(int x, uint32_t t) {
    return 74 + kso_sin32((uint32_t)x / 2u + t / 180u) * 3 / 127
              + kso_sin32((uint32_t)x / 5u + t / 320u) * 2 / 127;
}

/* Sloped netherrack banks on both sides, blocky hash texture. */
static void lv_banks(kso_canvas_t *c) {
    for (int x = 0; x <= 8; x++) {
        int top = 36 + (8 - x);
        for (int y = top; y < 128; y++) {
            kso_px(c, x, y, lv_hash2((uint32_t)(x >> 2), (uint32_t)(y >> 2)) > 60u);
        }
    }
    for (int x = 55; x < 64; x++) {
        int top = 36 + (x - 55);
        for (int y = top; y < 128; y++) {
            kso_px(c, x, y, lv_hash2((uint32_t)(x >> 2), (uint32_t)(y >> 2)) > 60u);
        }
    }
}

/* Lit pool below the wobbling surface, with hash glow flicker. */
static void lv_pool(kso_canvas_t *c, uint32_t t) {
    uint32_t flick = t / 120u;
    for (int x = 10; x <= 53; x++) {
        int sy = lv_surface_y(x, t);
        kso_vline(c, x, sy, 128 - sy, true);
        for (int y = sy + 2; y < 128; y += 2) {
            if (lv_hash2((uint32_t)x, (uint32_t)y ^ (flick << 8)) < 26u) {
                kso_px(c, x, y, false);
                kso_px(c, x, y + 1, false);
            }
        }
        kso_px(c, x, sy - 1, true); /* bright crust above the surface line */
    }
}

/* Bubbles rise through the pool and pop into expanding rings at the crust.
 * Rise is ease-in (buoyant acceleration) with a one-frame anticipation dip
 * before the pop; the ring bursts ease-out and a splash trails it by one
 * frame (follow-through). */
static void lv_bubbles(kso_canvas_t *c, uint32_t t) {
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t h = lv_hash(i * 7u + 13u);
        uint32_t period = 900u + (h & 7u) * 160u;
        uint32_t age = (t + (h >> 3u) * 131u) % period;
        uint32_t pop_at = period * 7u / 8u;
        int x = 12 + (int)((h >> 6u) % 40u);
        int surf = lv_surface_y(x, t);
        int span = 126 - surf;
        if (span < 10) span = 10;
        if (age > pop_at) {
            uint32_t pt = age - pop_at;
            uint32_t pdur = period - pop_at;
            int r = 1 + kmo_ease_out(pt, pdur) * 19 / 1000;
            /* ring dissolves through the Bayer matrix over its final 100 ms
               instead of vanishing at the cycle wrap */
            int lvl = pt > pdur - 100u ? kmo_fade_out_level(pt - (pdur - 100u), 100u) : 16;
            for (int dy = -r; dy <= r; dy++) {
                for (int dx = -r; dx <= r; dx++) {
                    int d2 = dx * dx + dy * dy;
                    if (d2 <= r * r && d2 > (r - 1) * (r - 1)) {
                        kmo_dither_px(c, x + dx, surf + dy, lvl);
                    }
                }
            }
            if (pt >= 100u && pt < 200u) { /* trailing splash */
                kso_px(c, x - 2, surf - 2, true);
                kso_px(c, x + 2, surf - 2, true);
                kso_px(c, x, surf - 3, true);
            }
        } else {
            bool dip = (age + 100u >= pop_at); /* anticipation wind-up */
            uint32_t rt = dip ? age - 100u : age;
            int prog = kmo_ease_in_long(rt, pop_at);
            int y = 126 - prog * span / 1000 + (dip ? 2 : 0);
            int rr = 1 + (int)(age / (period / 3u));
            kso_fill_circle(c, x, y, rr, false);
            kso_px(c, x, y, true);
        }
    }
}

static void lv_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* Magma block: double outline, shimmering cracks, rising heat pixels. */
static void lv_magma(kso_canvas_t *c, uint32_t t) {
    kso_rect(c, 10, 24, 44, 84, true);
    kso_rect(c, 12, 26, 40, 80, true);
    for (uint32_t k = 0; k < 3u; k++) {
        int px = 20 + (int)k * 12;
        for (int y = 28; y <= 104; y += 3) {
            int sway = kso_sin32((uint32_t)y / 3u + t / 140u + k * 9u) * 3 / 127;
            int x = px + sway;
            if (lv_hash2((uint32_t)x, (uint32_t)y ^ (t / 150u)) > 110u) {
                kso_vline(c, x, y, 3, true);
            }
            px = x + (int)(lv_hash((uint32_t)y + k * 31u) & 3u) - 1;
        }
    }
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = lv_hash(i * 17u + 5u);
        uint32_t period = 800u + (h & 7u) * 150u;
        uint32_t age = (t + (h >> 4u) * 173u) % period;
        /* Heat pixels accelerate upward (ease-in) and sway on a sine arc
         * instead of rising in a straight line; they fade in/out through
         * the Bayer matrix at the ends of their rise. */
        int prog = kmo_ease_in_long(age, period);
        int y = 104 - prog * 78 / 1000;
        int x = 14 + (int)((h >> 8u) % 36u)
              + kso_sin32(age / 90u + i * 5u) * 3 / 127;
        int lvl = age < 100u ? kmo_fade_in_level(age, 100u)
                : age > period - 100u ? kmo_fade_out_level(age - (period - 100u), 100u)
                : 16;
        kmo_dither_px(c, x, y, lvl);
        if ((h & 1u) != 0u) kmo_dither_px(c, x, y - 1, lvl);
    }
}

static void lv_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = lv_time(s);
    lv_banks(c);
    lv_pool(c, t);
    lv_bubbles(c, t);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "LAVA", true);
}

static void lv_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = lv_time(s);
    lv_magma(c, t);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "MAGMA", true);
    kso_fill_rect(c, 0, 114, 64, 14, false);
    kso_hline(c, 0, 114, 64, true);
    kso_draw_text(c, 2, 117, "WPM", true);
    lv_draw_u32(c, 26, 117, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) lv_render_left(c, s);
    else lv_render_right(c, s);
}
