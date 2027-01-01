// Animation: balanced
/*
 * PoC 225 — "Plasma Charge" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every pixel is deterministic from the state snapshot and now_ms; no
 * charge or particle history is stored. Five press detents model the capacitor:
 * each press adds 25%, and a press received at full charge vents the coil.
 * The firmware's rolling WPM plus recent activity drives the overheat warning.
 *
 * Motion: ease-out on the detent ramp, discharge bloom and shock front;
 * ease-in on the vent fade and cooling-drip fall (gravity); Bayer dither
 * for all fades. HERO: the charge/vent cycle — each left press ramps the
 * newest 25% detent in over 300 ms (a counter with weight), and a full-
 * charge press vents in an eased bloom + shock front. Anticipation: the
 * core dips 1 px on the press frame before swelling. SUPPORT: cooling
 * drips stagger 100 ms apart (500 ms cap) and outlive the flash (follow-
 * through). TEXTURE: corona dither and idle coolant bob (continuous loops).
 * Beat durations are multiples of 100 ms.
 *
 * Left:  an original emitter close-up with a central circle and four
 *        concentric coil rings filling from inside out. Hashed corona dither
 *        thickens with charge; a full-charge press makes a flash and an
 *        expanding, fading smoke ring.
 * Right: a ten-segment vertical charge gauge, large numeric percentage and
 *        WPM readout, flashing OVERHEAT warning, and cooling drips after venting.
 *
 * All artwork is original geometric pixel art; no franchise sprites or logos.
 */
#include "oled_canvas.h"

#define PLASMA_CHARGE_DETENTS 5u
#define PLASMA_DISCHARGE_MS   1200u
#define PLASMA_FLASH_MS       200u
#define PLASMA_OVERHEAT_WPM   80u
#define PLASMA_OVERHEAT_MS    4000u
#define PLASMA_CX             32
#define PLASMA_CY             59
#define PLASMA_COIL_COUNT     4

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits, fade-outs and gravity falls. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Edge latch for the animated detent (8 bytes, same pattern as drop-pod). */
static uint32_t plasma_last_left;
static uint32_t plasma_edge_ms;

static const int8_t PLASMA_COIL_R[PLASMA_COIL_COUNT] = {10, 16, 22, 28};

/* Original 7x7 emitter spark, row-major and MSB-first. */
static const uint8_t PLASMA_CORE_MASK[7] = {
    0x10u, /* ...#... */
    0x10u, /* ...#... */
    0x38u, /* ..###.. */
    0x7Cu, /* .#####. */
    0x38u, /* ..###.. */
    0x10u, /* ...#... */
    0x10u  /* ...#... */
};

/* Original 8x7 caution triangle; the interior stroke forms an exclamation. */
static const uint8_t PLASMA_WARN_MASK[7] = {
    0x18u, /* ...##... */
    0x24u, /* ..#..#.. */
    0x42u, /* .#....#. */
    0x5Au, /* .#.##..# */
    0x91u, /* #..#...# */
    0x81u, /* #......# */
    0xFFu  /* ######## */
};

static uint32_t plasma_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static uint32_t plasma_press_age(const kso_state_t *s) {
    if (s->left_presses == 0u && s->right_presses == 0u) return UINT32_MAX;
    return s->now_ms - s->last_press_ms;
}

/* 0, 25, 50, 75, 100; the wrap to zero is the just-fired detent. */
static uint32_t plasma_charge(const kso_state_t *s) {
    return (s->left_presses % PLASMA_CHARGE_DETENTS) * 25u;
}

/* Animated charge: on a left-press edge the newest detent ramps in over
 * 300 ms on an ease-out curve instead of snapping (a counter with weight);
 * the wrap to zero drains from FULL on the same curve. */
static uint32_t plasma_shown_charge(const kso_state_t *s) {
    uint32_t charge = plasma_charge(s);
    uint32_t age;
    int p;
    if (s->left_presses != plasma_last_left) {
        plasma_last_left = s->left_presses;
        plasma_edge_ms = s->now_ms;
    }
    age = s->now_ms - plasma_edge_ms;
    if (age >= 300u) return charge;
    p = ease_out((int)(age * 256u / 300u));
    if (charge == 0u) {
        return s->left_presses == 0u ? 0u : 100u - 100u * (uint32_t)p / 256u;
    }
    return (charge - 25u) + 25u * (uint32_t)p / 256u;
}

static bool plasma_discharging(const kso_state_t *s, uint32_t press_age) {
    return s->left_presses != 0u &&
           s->left_presses % PLASMA_CHARGE_DETENTS == 0u &&
           press_age < PLASMA_DISCHARGE_MS;
}

static bool plasma_overheat(const kso_state_t *s, uint32_t press_age) {
    return s->wpm >= PLASMA_OVERHEAT_WPM && press_age < PLASMA_OVERHEAT_MS;
}

/* Integer midpoint circle for the emitter housing and discharge shock front. */
static void plasma_ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    if (r <= 0) {
        kso_px(c, cx, cy, on);
        return;
    }
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        kso_px(c, cx + x, cy + y, on);
        kso_px(c, cx + y, cy + x, on);
        kso_px(c, cx - y, cy + x, on);
        kso_px(c, cx - x, cy + y, on);
        kso_px(c, cx - x, cy - y, on);
        kso_px(c, cx - y, cy - x, on);
        kso_px(c, cx + y, cy - x, on);
        kso_px(c, cx + x, cy - y, on);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* Angle zero points up; increasing angles travel clockwise. */
static void plasma_radial_point(int cx, int cy, int r, uint32_t angle,
                                int *x, int *y) {
    *x = cx + kso_sin32(angle) * r / 127;
    *y = cy + kso_sin32(angle + 24u) * r / 127;
}

/* One arc made from short sine-sampled segments, with optional coil teeth. */
static void plasma_arc(kso_canvas_t *c, int cx, int cy, int r,
                       int first, int last, bool teeth) {
    for (int a = first; a < last; a++) {
        int x0, y0, x1, y1;
        plasma_radial_point(cx, cy, r, (uint32_t)a, &x0, &y0);
        plasma_radial_point(cx, cy, r, (uint32_t)(a + 1), &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        if (teeth && (a & 3) == 0) {
            int ox, oy, ix, iy;
            plasma_radial_point(cx, cy, r + 2, (uint32_t)a, &ox, &oy);
            plasma_radial_point(cx, cy, r - 2, (uint32_t)a, &ix, &iy);
            kso_line(c, ix, iy, ox, oy, true);
        }
    }
}

/* Sparse unlit coils plus sequential solid charge arcs and moving tracers. */
static void plasma_coils(kso_canvas_t *c, const kso_state_t *s, uint32_t charge) {
    for (int i = 0; i < PLASMA_COIL_COUNT; i++) {
        int r = PLASMA_COIL_R[i];
        for (int a = 0; a < 32; a += 4) {
            plasma_arc(c, PLASMA_CX, PLASMA_CY, r, a, a + 1, false);
        }

        uint32_t base = (uint32_t)i * 25u;
        uint32_t fill = 0u;
        if (charge > base) {
            fill = charge - base;
            if (fill > 25u) fill = 25u;
        }
        int lit = (int)(fill * 32u / 25u);
        if (lit <= 0) continue;
        plasma_arc(c, PLASMA_CX, PLASMA_CY, r, 0, lit, true);

        uint32_t span = (uint32_t)lit;
        uint32_t a = (s->now_ms / 70u + (uint32_t)i * 7u) % span;
        int x, y;
        plasma_radial_point(PLASMA_CX, PLASMA_CY, r, a, &x, &y);
        kso_fill_rect(c, x - 1, y - 1, 3, 3, true);
        kso_px(c, x, y, false);
    }
}

/* Hash-thresholded annulus: density and shimmer rise with charge and heat. */
static void plasma_corona(kso_canvas_t *c, const kso_state_t *s,
                          uint32_t charge, bool overheat) {
    int density = 6 + (int)(charge * 150u / 100u);
    if (overheat) density += 30;
    uint32_t tick = s->now_ms / 90u;

    for (int y = PLASMA_CY - 39; y <= PLASMA_CY + 39; y++) {
        int dy = y - PLASMA_CY;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int dx = x - PLASMA_CX;
            int r2 = dx * dx + dy * dy;
            if (r2 < 29 * 29 || r2 > 39 * 39) continue;
            int falloff = (r2 - 29 * 29) / 40;
            uint32_t h = plasma_hash((uint32_t)x * 11u +
                                     (uint32_t)y * 37u + tick * 101u);
            if ((int)h < density - falloff) kso_px(c, x, y, true);
        }
    }
}

static void plasma_core(kso_canvas_t *c, const kso_state_t *s, uint32_t charge) {
    int pulse = kso_sin32(s->now_ms / 160u) > 110 ? 1 : 0;
    int r = 2 + (int)(charge * 3u / 100u) + pulse;
    /* Anticipation: the core dips 1 px on the press frame before swelling
     * into the new detent. */
    if (s->left_presses != 0u && s->now_ms - plasma_edge_ms < 100u) r -= 1;
    if (r < 1) r = 1;
    plasma_ring(c, PLASMA_CX, PLASMA_CY, 7, true);
    kso_fill_circle(c, PLASMA_CX, PLASMA_CY, r, true);
    kso_blit_mask(c, PLASMA_CX - 3, PLASMA_CY - 3, 7, 7,
                  PLASMA_CORE_MASK, false);
    kso_px(c, PLASMA_CX, PLASMA_CY, true);
}

/* Full-charge press: a bright star flash, then an expanding hashed smoke ring. */
static void plasma_discharge(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    if (age >= PLASMA_DISCHARGE_MS) return;

    if (age < PLASMA_FLASH_MS) {
        int core_r = 5 + (int)(age / 50u);
        /* Ease-out bloom: the star expands fast, then decelerates. */
        int outer = 25 + ease_out((int)(age * 256u / PLASMA_FLASH_MS)) * 15 / 256;
        int opacity = 16;
        if (age >= 100u) {
            opacity = 16 - ease_in((int)((age - 100u) * 256u / 100u)) * 16 / 256;
        }
        kso_fill_circle(c, PLASMA_CX, PLASMA_CY, core_r, true);
        kso_fill_circle(c, PLASMA_CX, PLASMA_CY, 2, false);
        for (uint32_t i = 0u; i < 16u; i++) {
            uint32_t a = i * 2u + (seed & 1u);
            int x0, y0, x1, y1;
            plasma_radial_point(PLASMA_CX, PLASMA_CY, 7, a, &x0, &y0);
            plasma_radial_point(PLASMA_CX, PLASMA_CY, outer, a, &x1, &y1);
            if (bayer_lit(x1, y1, opacity)) kso_line(c, x0, y0, x1, y1, true);
        }
        plasma_ring(c, PLASMA_CX, PLASMA_CY, outer - 3, true);
    }

    if (age >= 100u) {
        /* Ease-out shock front with a Bayer fade across the full vent. */
        int r = 9 + ease_out((int)(age * 256u / PLASMA_DISCHARGE_MS)) * 34 / 256;
        int opacity = 16 - ease_in((int)(age * 256u / PLASMA_DISCHARGE_MS)) * 16 / 256;
        uint32_t shimmer = age / 100u;
        for (uint32_t i = 0u; i < 32u; i++) {
            uint32_t h = plasma_hash(i * 19u + seed * 13u + shimmer * 47u);
            int x0, y0, x1, y1;
            plasma_radial_point(PLASMA_CX, PLASMA_CY, r, i, &x0, &y0);
            plasma_radial_point(PLASMA_CX, PLASMA_CY, r, (i + 1u) & 31u, &x1, &y1);
            if (!bayer_lit(x0, y0, opacity)) continue;
            if (age < 400u) {
                kso_line(c, x0, y0, x1, y1, true);
            } else {
                kso_px(c, x0, y0, true);
                if ((h & 1u) != 0u) {
                    int xs, ys;
                    plasma_radial_point(PLASMA_CX, PLASMA_CY, r - 3, i, &xs, &ys);
                    kso_px(c, xs, ys, true);
                }
            }
        }
    }
}

static void plasma_text_2x(kso_canvas_t *c, int x, int y, const char *text) {
    for (; *text; text++, x += 12) {
        unsigned char ch = (unsigned char)*text;
        if (ch < 32u || ch > 126u) ch = '?';
        const uint8_t *glyph = KSO_FONT_5X7[ch - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((glyph[col] & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

static int plasma_text_2x_width(const char *text) {
    size_t len = strlen(text);
    return len == 0u ? 0 : (int)(len * 12u - 2u);
}

static void plasma_percent(kso_canvas_t *c, uint32_t charge) {
    char digits[4];
    int n = 0;
    if (charge >= 100u) {
        digits[n++] = '1';
        digits[n++] = '0';
        digits[n++] = '0';
    } else if (charge >= 10u) {
        digits[n++] = (char)('0' + (charge / 10u) % 10u);
        digits[n++] = (char)('0' + charge % 10u);
    } else {
        digits[n++] = (char)('0' + charge);
    }
    digits[n] = '\0';

    int number_w = plasma_text_2x_width(digits);
    int total_w = number_w + 2 + 5;
    int x = 21 + (42 - total_w) / 2;
    plasma_text_2x(c, x, 35, digits);
    kso_draw_text(c, x + number_w + 2, 41, "%", true);
}

/* Ten outlined cells; the active cell fills partially from bottom to top. */
static void plasma_gauge(kso_canvas_t *c, uint32_t charge) {
    for (int i = 0; i < 10; i++) {
        int y = 92 - i * 8;
        kso_rect(c, 3, y, 14, 6, true);
        uint32_t base = (uint32_t)i * 10u;
        uint32_t level = 0u;
        if (charge > base) {
            level = charge - base;
            if (level > 10u) level = 10u;
        }
        int h = (int)(level * 4u / 10u);
        if (h > 0) kso_fill_rect(c, 5, y + 5 - h, 10, h, true);
    }
    kso_vline(c, 1, 20, 79, true);
    kso_hline(c, 1, 20, 4, true);
    kso_hline(c, 1, 98, 4, true);
}

static void plasma_wpm(kso_canvas_t *c, uint8_t wpm) {
    char digits[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    int x = 21 + (42 - plasma_text_2x_width(digits)) / 2;
    plasma_text_2x(c, x, 65, digits);
}

/* Post-discharge droplets have individual delays, gravity-eased travel,
 * and a Bayer fade. Support stagger: 100 ms apart, capped at 500 ms; the
 * last drip lands 1200 ms in — one frame after the vent ends (follow-
 * through). */
static void plasma_cooling_drips(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    for (uint32_t i = 0u; i < 6u; i++) {
        uint32_t delay = i < 5u ? i * 100u : 500u;
        if (age < delay) continue;
        uint32_t t = age - delay;
        if (t >= 700u) continue;
        uint32_t h = plasma_hash(i * 31u + seed * 17u);
        int x = 5 + (int)i * 10 + (int)(h & 3u) - 1;
        /* Ease-in fall: droplets accelerate under gravity. */
        int y = 113 + ease_in((int)(t * 256u / 700u)) * 18 / 256;
        int opacity = 16;
        if (t >= 400u) {
            opacity = 16 - ease_in((int)((t - 400u) * 256u / 300u)) * 16 / 256;
        }
        if (!bayer_lit(x, y, opacity)) continue;
        kso_px(c, x, y, true);
        kso_vline(c, x, y + 1, t < 400u ? 3 : 1, true);
    }
}

static void plasma_idle_coolant(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 3u; i++) {
        int dy = kso_sin32(now_ms / 320u + i * 8u) * 2 / 127;
        kso_fill_rect(c, 20 + (int)i * 12, 125 + dy, 3, 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = plasma_press_age(s);
    uint32_t charge = plasma_charge(s);
    /* Animated detent: the newest 25% ramps in over 300 ms (ease-out). */
    uint32_t shown = plasma_shown_charge(s);
    bool discharging = plasma_discharging(s, age);
    bool overheat = plasma_overheat(s, age);

    kso_draw_text_centered(c, 32, 2, "PLASMA", true);
    kso_draw_text_centered(c, 32, 11, "EMITTER", true);
    kso_hline(c, 4, 20, 56, true);

    plasma_corona(c, s, shown, overheat);
    plasma_coils(c, s, shown);
    plasma_core(c, s, shown);
    if (discharging) plasma_discharge(c, age, s->left_presses);

    kso_hline(c, 2, 102, 60, true);
    if (discharging) {
        kso_draw_text_centered(c, 32, 107, "DISCHARGE", true);
    } else if (overheat && kso_sin32(s->now_ms / 90u) >= 0) {
        kso_draw_text_centered(c, 32, 107, "OVERHEAT", true);
    } else if (charge == 100u) {
        kso_draw_text_centered(c, 32, 107, "FULL", true);
    } else if (age < 1600u) {
        kso_draw_text_centered(c, 32, 107, "CHARGING", true);
    } else {
        kso_draw_text_centered(c, 32, 107, "STANDBY", true);
    }
    kso_draw_text(c, 2, 120, "WPM", true);
    char wpm[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 43, 120, wpm, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = plasma_press_age(s);
    uint32_t charge = plasma_charge(s);
    uint32_t shown = plasma_shown_charge(s);
    bool discharging = plasma_discharging(s, age);
    bool overheat = plasma_overheat(s, age);

    kso_draw_text_centered(c, 32, 2, "PLASMA", true);
    kso_draw_text_centered(c, 32, 11, "CHARGE", true);
    plasma_gauge(c, shown);

    kso_draw_text_centered(c, 42, 22, "CELL", true);
    plasma_percent(c, shown);
    kso_draw_text_centered(c, 42, 55, "WPM", true);
    plasma_wpm(c, s->wpm);
    const char *cell_status = discharging ? "VENT" :
                              (charge == 100u ? "FULL" :
                              (overheat ? "HOT" : "OK"));
    kso_draw_text_centered(c, 42, 85, cell_status, true);

    kso_hline(c, 2, 102, 60, true);
    if (overheat) {
        bool lit_band = kso_sin32(s->now_ms / 90u) >= 0;
        if (lit_band) kso_fill_rect(c, 0, 103, 64, 12, true);
        kso_blit_mask(c, 2, 105, 8, 7, PLASMA_WARN_MASK, !lit_band);
        kso_draw_text(c, 12, 105, "OVERHEAT", !lit_band);
    } else {
        const char *status = discharging ? "VENTING" :
                             (charge == 100u ? "FULL" : "NOMINAL");
        kso_draw_text_centered(c, 32, 105, status, true);
    }

    if (discharging) {
        plasma_cooling_drips(c, age, s->left_presses);
    } else {
        kso_draw_text_centered(c, 32, 116,
                               overheat ? "VENT OPEN" : "COOLANT OK", true);
        plasma_idle_coolant(c, s->now_ms);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
