// Animation: balanced
/*
 * PoC 54 — "Foldspace Navigator" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep
 * after 60 s. Every pixel is derived from now_ms and the state snapshot;
 * there is no persistent state. WPM and a recent press bend the route and
 * shorten the interval between folds.
 *
 * Left:  a tall glass spice-suspension cylinder with moving horizontal
 *        bands and suspended motes. An original geometric hooded pilot
 *        floats inside; a tiny skiff waits outside the glass. The layer
 *        name and WPM sit below the column.
 * Right: two fixed desert beacons, A and B, joined by a dotted quadratic
 *        fold route. The skiff jumps between route stops, folding briefly
 *        at each stop. Even layers seek A and odd layers seek B; the layer
 *        name and WPM are navigation readouts below the dunes.
 *
 * All artwork is original geometric pixel art, not a copied sprite or logo.
 *
 * Motion: ease-out family. HERO: the skiff's fold-jump — each leg ends with
 * a 100 ms anticipation fold (wings tuck before the jump, not after), and
 * the departure trail burns bright for one frame after landing before
 * fading to a Bayer-dithered memory (follow-through). SUPPORT: the route
 * control point sways on quantized sines; the press pulse decays with
 * ease_out over 1400 ms (fast drop, gentle tail) instead of a linear ramp.
 * STAGGER: after each press a light pulse travels the route from A to B,
 * dot groups lighting 100 ms apart (4 dots per frame, 400 ms total, under
 * the 500 ms cap), each dot thickening through the Bayer dither. TEXTURE:
 * sky stars twinkle through a 4x4 Bayer dither; cylinder bands and zero-g
 * motes drift on slow quantized sines. Jump intervals are quantized so
 * every leg is a whole number of 100 ms frames. All durations are
 * multiples of 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define NAV_HOOD_W 25
#define NAV_HOOD_H 40
#define NAV_ROUTE_STEPS 16
#define NAV_JUMP_STOPS 8u
#define NAV_A_X 11
#define NAV_B_X 53
#define NAV_BEACON_Y 60
#define NAV_BASE_Y 84

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer ordered-dither matrix; pixel painted if threshold < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither pixel: level 0..16 simulates opacity on the 1-bit panel. */
static inline void dither_px(kso_canvas_t *c, int x, int y, int level, bool on) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, on);
}

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: gentle start, fast end (exits). */

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */

/* Elapsed time as 0..256 progress over a 100 ms-quantized duration. */
static inline int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0u || elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

/* Original hooded silhouette, row-major MSB-first, 25 pixels per row. */
static const uint8_t NAV_HOOD_MASK[NAV_HOOD_H * 4] = {
    0x00, 0x08, 0x00, 0x00, /* 00 */
    0x00, 0x1C, 0x00, 0x00, /* 01 */
    0x00, 0x3E, 0x00, 0x00, /* 02 */
    0x00, 0x7F, 0x00, 0x00, /* 03 */
    0x00, 0xFF, 0x80, 0x00, /* 04 */
    0x01, 0xFF, 0xC0, 0x00, /* 05 */
    0x03, 0xFF, 0xE0, 0x00, /* 06 */
    0x07, 0xFF, 0xF0, 0x00, /* 07 */
    0x0F, 0xFF, 0xF8, 0x00, /* 08 */
    0x1F, 0xFF, 0xFC, 0x00, /* 09 */
    0x3F, 0xFF, 0xFE, 0x00, /* 10 */
    0x7F, 0xFF, 0xFF, 0x00, /* 11 */
    0xFF, 0xFF, 0xFF, 0x80, /* 12 */
    0xFF, 0xFF, 0xFF, 0x80, /* 13 */
    0xFF, 0xFF, 0xFF, 0x80, /* 14 */
    0x7F, 0xFF, 0xFF, 0x00, /* 15 */
    0x7F, 0xFF, 0xFF, 0x00, /* 16 */
    0xFF, 0xFF, 0xFF, 0x80, /* 17 */
    0xFF, 0xFF, 0xFF, 0x80, /* 18 */
    0xFF, 0xFF, 0xFF, 0x80, /* 19 */
    0xFF, 0xFF, 0xFF, 0x80, /* 20 */
    0xFF, 0xFF, 0xFF, 0x80, /* 21 */
    0xFF, 0xFF, 0xFF, 0x80, /* 22 */
    0xFF, 0xFF, 0xFF, 0x80, /* 23 */
    0xFF, 0xFF, 0xFF, 0x80, /* 24 */
    0xFF, 0xFF, 0xFF, 0x80, /* 25 */
    0xFF, 0xFF, 0xFF, 0x80, /* 26 */
    0xFF, 0xFF, 0xFF, 0x80, /* 27 */
    0xFF, 0xFF, 0xFF, 0x80, /* 28 */
    0xFF, 0xFF, 0xFF, 0x80, /* 29 */
    0xFF, 0xFF, 0xFF, 0x80, /* 30 */
    0xFF, 0xFF, 0xFF, 0x80, /* 31 */
    0xFF, 0xFF, 0xFF, 0x80, /* 32 */
    0xFF, 0xFF, 0xFF, 0x80, /* 33 */
    0xFF, 0xFF, 0xFF, 0x80, /* 34 */
    0xFF, 0xFF, 0xFF, 0x80, /* 35 */
    0xFF, 0xFF, 0xFF, 0x80, /* 36 */
    0xFF, 0xFF, 0xFF, 0x80, /* 37 */
    0xFF, 0xFF, 0xFF, 0x80, /* 38 */
    0x7F, 0xFF, 0xFF, 0x00, /* 39 */
};

/* Two original geometric skiff frames: open wings and folded wings. */
static const uint8_t NAV_SHIP_OPEN[7] = {
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x7E, /* .######. */
    0xFF, /* ######## */
    0x7E, /* .######. */
    0x24, /* ..#..#.. */
    0x42, /* .#....#. */
};

static const uint8_t NAV_SHIP_FOLD[7] = {
    0x08, /* ....#... */
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x7E, /* .######. */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x08, /* ....#... */
};

/* Small deterministic hash for fixed particle and star placement. */
static uint32_t nav_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* A press leaves a short, wrap-safe impulse that decays over 1.4 s on an
 * ease-out shape (fast drop, gentle tail) instead of a linear ramp. */
static int nav_press_pulse(const kso_state_t *s) {
    uint32_t age;
    if (s->last_press_ms == 0u) return 0;
    age = s->now_ms - s->last_press_ms;
    if (age >= 1400u) return 0;
    return (256 - ease_out(progress256(age, 1400u))) * 6 / 256;
}

/* Typing energy is deliberately bounded so all route geometry stays small. */
static int nav_energy(const kso_state_t *s) {
    int e = (int)(s->wpm / 18u);
    if (nav_press_pulse(s) > 0) e += 4;
    if (e > 8) e = 8;
    return e;
}

/* Higher energy means a shorter jump interval. Quantized so each of the
 * 8 legs is a whole number of 100 ms frames (300/200/100 ms per leg). */
static uint32_t nav_jump_interval(const kso_state_t *s) {
    uint32_t interval = 2400u - (uint32_t)(nav_energy(s) / 3) * 800u;
    if (interval < 800u) return 800u;
    return interval;
}

static void nav_wpm(kso_canvas_t *c, int y, uint8_t wpm) {
    char text[8] = {'W', 'P', 'M', ' ', '0', '0', '0', '\0'};
    text[4] = (char)('0' + (wpm / 100u) % 10u);
    text[5] = (char)('0' + (wpm / 10u) % 10u);
    text[6] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, y, text, true);
}

/* Integer ellipse, using the SDK sine for both axes (cos = phase + 8). */
static void nav_ellipse(kso_canvas_t *c, int cx, int cy, int rx, int ry) {
    int old_x = cx;
    int old_y = cy + ry;
    for (int i = 1; i <= 32; i++) {
        int x = cx + kso_sin32((uint32_t)i) * rx / 127;
        int y = cy + kso_sin32((uint32_t)i + 8u) * ry / 127;
        kso_line(c, old_x, old_y, x, y, true);
        old_x = x;
        old_y = y;
    }
}

/* Glass column and its animated, dashed spice bands. */
static void nav_cylinder(kso_canvas_t *c, uint32_t now_ms) {
    nav_ellipse(c, 32, 21, 20, 4);
    nav_ellipse(c, 32, 99, 20, 4);
    kso_vline(c, 12, 21, 79, true);
    kso_vline(c, 52, 21, 79, true);

    for (int i = 0; i < 7; i++) {
        int y = 29 + i * 10 +
                (kso_sin32(now_ms / 200u + (uint32_t)i * 5u) * 2) / 127;
        uint32_t dash = now_ms / 100u;
        for (int x = 15; x <= 49; x++) {
            uint32_t ux = (uint32_t)x;
            if (((ux + (uint32_t)i * 5u + dash) & 7u) < 5u)
                kso_px(c, x, y, true);
            if (((ux + (uint32_t)i * 3u + dash) & 7u) < 2u)
                kso_px(c, x, y + 1, true);
        }
    }
}

/* Zero-g motes: fixed hashed lanes with sine bob and deterministic twinkle. */
static void nav_particles(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 18u; i++) {
        uint32_t h = nav_hash(i + 3u);
        int x = 15 + (int)(h % 35u);
        int base_y = 25 + (int)((h * 11u + i * 7u) % 68u);
        int y = base_y + (kso_sin32(now_ms / 100u + i * 3u) * 5) / 127;
        if (y < 24 || y > 94) continue;
        if (((h + now_ms / 200u + i) & 3u) == 0u) continue;
        kso_px(c, x, y, true);
        if ((h & 3u) == 0u) kso_px(c, x + 1, y, true);
    }
}

/* Draw the mask, then cut a dark visor opening and simple robe folds. */
static void nav_hood(kso_canvas_t *c, int x, int y) {
    kso_blit_mask(c, x, y, NAV_HOOD_W, NAV_HOOD_H, NAV_HOOD_MASK, true);

    for (int dy = -6; dy <= 6; dy++) {
        for (int dx = -5; dx <= 5; dx++) {
            if (dx * dx * 36 + dy * dy * 25 <= 900)
                kso_px(c, x + 12 + dx, y + 14 + dy, false);
        }
    }
    kso_hline(c, x + 9, y + 14, 7, true);       /* narrow visor slit */

    for (int row = 23; row <= 38; row++) {
        kso_px(c, x + 12, y + row, false);
        if (row >= 25) {
            int d = (row - 23) / 5;
            kso_px(c, x + 7 - d, y + row, false);
            kso_px(c, x + 17 + d, y + row, false);
        }
    }
    for (int col = 2; col < 24; col += 4)
        kso_px(c, x + col, y + 39, false);       /* broken hem */
}

static void nav_glass_highlights(kso_canvas_t *c) {
    for (int y = 27; y < 96; y += 4) {
        kso_px(c, 15, y, true);
        kso_px(c, 49, y + 2, true);
    }
    kso_line(c, 16, 29, 18, 40, true);
}

static void nav_left_ship(kso_canvas_t *c, const kso_state_t *s, int energy) {
    int y = 52 + (kso_sin32(s->now_ms / 200u) * 6) / 127 - energy / 2;
    bool folding = kso_sin32(s->now_ms / 100u + (uint32_t)energy * 3u) > 90;
    const uint8_t *sprite = folding ? NAV_SHIP_FOLD : NAV_SHIP_OPEN;
    kso_line(c, 52, y + 3, 54, y + 3, true);
    kso_px(c, 53, y + 6, true);
    kso_px(c, 52, y + 7, true);
    kso_blit_mask(c, 55, y, 8, 7, sprite, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = nav_energy(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    int hood_x = 20 + (kso_sin32(s->now_ms / 400u) * 2) / 127;
    int hood_y = 43 + (kso_sin32(s->now_ms / 300u + 4u) * 3) / 127 - energy / 3;

    kso_draw_text_centered(c, 32, 2, "SPICE LAB", true);
    nav_cylinder(c, s->now_ms);
    nav_particles(c, s->now_ms);
    nav_hood(c, hood_x, hood_y);
    nav_glass_highlights(c);
    nav_left_ship(c, s, energy);

    kso_hline(c, 2, 105, 60, true);
    kso_draw_marquee_centered(c, 1, 62, 108, lname, s->now_ms, true);
    nav_wpm(c, 119, s->wpm);
}

/* The control point moves with typing; the two endpoints never move. */
static void nav_route_control(const kso_state_t *s, int *cx, int *cy) {
    int energy = nav_energy(s);
    int pulse = nav_press_pulse(s);
    int sway = kso_sin32(s->now_ms / 200u);
    int lift = kso_sin32(s->now_ms / 200u + 7u);
    *cx = 32 + energy * 2 + (sway * (2 + energy / 2)) / 127;
    *cy = 27 - energy * 2 - pulse + (lift * 2) / 127;
    if (*cx < 20) *cx = 20;
    if (*cx > 56) *cx = 56;
    if (*cy < 14) *cy = 14;
    if (*cy > 31) *cy = 31;
}

/* Quadratic Bezier point for t=0..16, with fixed A/B endpoints. */
static void nav_route_point(int t, int cx, int cy, int *x, int *y) {
    int u = NAV_ROUTE_STEPS - t;
    int uu = u * u;
    int tt = t * t;
    int ut = 2 * u * t;
    *x = (uu * NAV_A_X + ut * cx + tt * NAV_B_X) /
         (NAV_ROUTE_STEPS * NAV_ROUTE_STEPS);
    *y = (uu * NAV_BEACON_Y + ut * cy + tt * NAV_BEACON_Y) /
         (NAV_ROUTE_STEPS * NAV_ROUTE_STEPS);
}

static void nav_fold_gate(kso_canvas_t *c, int x, int y) {
    kso_px(c, x, y - 2, true);
    kso_px(c, x - 1, y - 1, true);
    kso_px(c, x + 1, y - 1, true);
    kso_px(c, x - 2, y, true);
    kso_px(c, x + 2, y, true);
    kso_px(c, x - 1, y + 1, true);
    kso_px(c, x + 1, y + 1, true);
    kso_px(c, x, y + 2, true);
}

/* STAGGER: after each press a light pulse travels the route from A to B —
 * dot groups light 100 ms apart (4 dots per frame, 400 ms total, under the
 * 500 ms cap), each dot thickening through the Bayer dither for 200 ms
 * there-and-back. The route itself never disappears. */
static void nav_route(kso_canvas_t *c, int cx, int cy, uint32_t age) {
    for (int t = 0; t <= NAV_ROUTE_STEPS; t++) {
        int x, y;
        if ((t & 1) != 0 && t != NAV_ROUTE_STEPS) continue;
        nav_route_point(t, cx, cy, &x, &y);
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
        uint32_t delay = (uint32_t)(t / 4) * 100u;
        if (age >= delay && age < delay + 200u) {
            uint32_t tt = age - delay;
            int p = tt < 100u ? progress256(tt, 100u)
                              : progress256(delay + 200u - age, 100u);
            int boost = (ease_out(p) * 16) / 256;
            dither_px(c, x, y + 1, boost, true);
            dither_px(c, x + 1, y + 1, boost, true);
        }
        if (t == NAV_ROUTE_STEPS / 2) nav_fold_gate(c, x, y);
    }
}

static int nav_dune_y(int x, int base, int amp, uint32_t phase) {
    return base + (kso_sin32(phase + (uint32_t)x / 3u) * amp) / 127 +
           (kso_sin32(phase * 2u + (uint32_t)x / 5u + 9u) * (amp / 2)) / 127;
}

/* Two moving ridge lines and sparse hatch marks make an original desert. */
static void nav_dunes(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t rear_phase = now_ms / 300u;
    uint32_t front_phase = now_ms / 200u + 11u;
    int old_y = nav_dune_y(0, 88, 3, rear_phase);
    for (int x = 2; x <= 64; x += 2) {
        int y = nav_dune_y(x, 88, 3, rear_phase);
        kso_line(c, x - 2, old_y, x, y, true);
        old_y = y;
    }
    old_y = nav_dune_y(0, 96, 3, front_phase);
    for (int x = 2; x <= 64; x += 2) {
        int y = nav_dune_y(x, 96, 3, front_phase);
        kso_line(c, x - 2, old_y, x, y, true);
        old_y = y;
    }
    for (int x = 2; x < 64; x += 5) {
        int y = nav_dune_y(x, 96, 3, front_phase);
        kso_vline(c, x, y + 2, 2 + (x & 3), true);
    }
}

static void nav_sky(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = nav_hash(i + 41u);
        int x = 3 + (int)(h % 58u);
        int y = 20 + (int)((h * 5u + i * 11u) % 31u);
        /* TEXTURE: Bayer-dithered twinkle on a quantized sine. */
        int level = (kso_sin32(now_ms / 200u + i * 4u) + 127) * 16 / 254;
        dither_px(c, x, y, level, true);
        if ((h & 7u) == 0u && level > 8) {
            dither_px(c, x - 1, y, level - 8, true);
            dither_px(c, x + 1, y, level - 8, true);
            dither_px(c, x, y - 1, level - 8, true);
            dither_px(c, x, y + 1, level - 8, true);
        }
    }
}

/* Fixed mast and base; only the destination lamp and its rays change. */
static void nav_beacon(kso_canvas_t *c, int x, bool active,
                       const char *label, uint32_t now_ms) {
    kso_vline(c, x, NAV_BEACON_Y + 4, NAV_BASE_Y - NAV_BEACON_Y - 4, true);
    kso_line(c, x, NAV_BEACON_Y + 4, x - 4, NAV_BEACON_Y + 10, true);
    kso_line(c, x, NAV_BEACON_Y + 4, x + 4, NAV_BEACON_Y + 10, true);
    kso_hline(c, x - 5, NAV_BASE_Y, 11, true);
    kso_line(c, x - 5, NAV_BASE_Y, x - 8, NAV_BASE_Y + 4, true);
    kso_line(c, x + 5, NAV_BASE_Y, x + 8, NAV_BASE_Y + 4, true);

    if (active) {
        kso_fill_circle(c, x, NAV_BEACON_Y, 3, true);
        if (kso_sin32(now_ms / 200u) > -40) {
            kso_px(c, x - 5, NAV_BEACON_Y, true);
            kso_px(c, x + 5, NAV_BEACON_Y, true);
            kso_px(c, x, NAV_BEACON_Y - 5, true);
        }
    } else {
        kso_fill_circle(c, x, NAV_BEACON_Y, 3, false);
        kso_px(c, x, NAV_BEACON_Y - 3, true);
        kso_px(c, x, NAV_BEACON_Y + 3, true);
        kso_px(c, x - 3, NAV_BEACON_Y, true);
        kso_px(c, x + 3, NAV_BEACON_Y, true);
        kso_px(c, x - 2, NAV_BEACON_Y - 2, true);
        kso_px(c, x + 2, NAV_BEACON_Y - 2, true);
        kso_px(c, x - 2, NAV_BEACON_Y + 2, true);
        kso_px(c, x + 2, NAV_BEACON_Y + 2, true);
    }

    kso_fill_rect(c, x - 3, 69, 7, 9, false);
    kso_rect(c, x - 4, 68, 9, 11, true);
    kso_draw_text_centered(c, x, 70, label, true);
}

/* Quantized route stops make the skiff jump rather than glide. */
static void nav_ship_on_route(kso_canvas_t *c, const kso_state_t *s,
                              int cx, int cy) {
    uint32_t interval = nav_jump_interval(s);
    uint32_t leg_ms = interval / NAV_JUMP_STOPS;
    uint32_t leg = (s->now_ms / leg_ms) % NAV_JUMP_STOPS;
    bool seek_b = (s->layer & 1u) != 0u;
    int t, trail_t, x, y, trail_x, trail_y;
    uint32_t phase;
    bool folding;
    const uint8_t *sprite;

    if (!seek_b) leg = (NAV_JUMP_STOPS - 1u) - leg;
    t = (int)(leg * (uint32_t)NAV_ROUTE_STEPS / (NAV_JUMP_STOPS - 1u));
    nav_route_point(t, cx, cy, &x, &y);

    trail_t = t + (seek_b ? -1 : 1);
    if (trail_t < 0) trail_t = 0;
    if (trail_t > NAV_ROUTE_STEPS) trail_t = NAV_ROUTE_STEPS;
    nav_route_point(trail_t, cx, cy, &trail_x, &trail_y);

    phase = s->now_ms % leg_ms;
    if (trail_t != t) {
        /* Follow-through: the departure trail burns bright for one frame
         * (100 ms) after landing, then fades to a dithered memory. */
        int level = phase < 100u ? 16 : 5;
        dither_px(c, trail_x, trail_y, level, true);
        dither_px(c, (trail_x + x) / 2, (trail_y + y) / 2, level, true);
    }

    /* Anticipation: fold the wings during the last 100 ms of a leg, before
     * the jump, instead of after it. */
    folding = phase + 100u >= leg_ms;
    sprite = folding ? NAV_SHIP_FOLD : NAV_SHIP_OPEN;
    kso_blit_mask(c, x - 4, y - 3, 8, 7, sprite, true);
    if (folding) {
        kso_px(c, x - 5, y - 4, true);
        kso_px(c, x + 5, y - 4, true);
        kso_px(c, x - 5, y + 4, true);
        kso_px(c, x + 5, y + 4, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bool seek_b = (s->layer & 1u) != 0u;
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    uint32_t age = s->last_press_ms != 0u ?
                   s->now_ms - s->last_press_ms : 0xFFFFFFFFu;
    int cx, cy;

    kso_draw_text_centered(c, 32, 2, "FOLDSPACE", true);
    kso_draw_text_centered(c, 32, 12, seek_b ? "DEST B" : "DEST A", true);
    nav_sky(c, s->now_ms);
    nav_route_control(s, &cx, &cy);
    nav_route(c, cx, cy, age);
    nav_dunes(c, s->now_ms);
    nav_beacon(c, NAV_A_X, !seek_b, "A", s->now_ms);
    nav_beacon(c, NAV_B_X, seek_b, "B", s->now_ms);
    nav_ship_on_route(c, s, cx, cy);

    kso_hline(c, 2, 105, 60, true);
    kso_draw_marquee_centered(c, 1, 62, 108, lname, s->now_ms, true);
    nav_wpm(c, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
