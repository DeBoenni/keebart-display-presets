// Animation: always
/*
 * PoC 225 — "Moonlit Caravan" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. This original Dune-homage night scene is
 * stateless and deterministic from now_ms plus the state snapshot. A slow
 * sine carries the idle caravan; a recent-press envelope adds an eased sway
 * and a staggered hop. All artwork is original geometric pixel work.
 *
 * Left:  a fixed cratered moon mask, sparse fixed stars, three dune contours,
 *        three tiny covered carriers, and long shadows sliding over the
 *        moonlit front ridge. Typing quickens the caravan; idle stays quiet.
 * Right: a caravan manifest. Water, spice, and crew silhouettes fill from
 *        press counters, the layer name is the route, lock bits are warning
 *        seals, and the last key is a clipped radio message.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 * - Easing family: decelerate. Activity attack, cargo fade-in use ease_out;
 *   activity release uses ease_in; the per-press caravan sway is a symmetric
 *   ease_in_out there-and-back. Raw sine remains only on ambient loops
 *   (idle drift, bob, shadow slide, star twinkle), which is allowed.
 * - Layers: HERO = the carrier hop: 100ms anticipation dip, then a 400ms
 *   parabolic sine arc, lead carrier first and trailers staggered 100ms
 *   each (200ms total). SUPPORT = shadows that repeat the hop lagged 1
 *   frame (follow-through), cargo top-rows fading in over 200ms, seal
 *   sparkles and radio bars. TEXTURE = slow idle drift, star twinkle at
 *   Bayer density; the moon, dunes, and small stars hold still as anchors.
 * - Timing: every duration and phase step is a multiple of 100ms
 *   (100/200/400/500/2000ms windows; sine phases step on 100ms ticks).
 * - Anticipation: each carrier dips 1px for 100ms before its arc.
 *   Follow-through: shadows repeat the hop 100ms late; cargo rows fade in
 *   after the press that filled them.
 */
#include "oled_canvas.h"

#define DC_RECENT_MS 2000u
#define DC_FRONT_BASE 107
#define DC_FRONT_AMP 4
#define DC_FRONT_PHASE 21u
#define DC_FRONT_SLOPE 1

/* Motion timing — all multiples of 100ms (1 frame at 10fps). */
#define DC_HOP_MS      500u  /* 100ms anticipation + 400ms arc */
#define DC_STAGGER_MS  100u  /* per-carrier hop stagger (1 frame) */

/* --- Motion toolkit (see docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer matrix: a pixel is on when BAYER4[(y&3)*4+(x&3)] < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither "opacity" test, level 0..16 (16 = fully on). */
static bool dither_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < (uint8_t)level;
}

static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    kso_px(c, x, y, dither_hit(x, y, level));
}

/* Dithered variant of kso_blit_mask: set bits paint only where the Bayer
 * threshold passes, simulating opacity `level` (0..16) on a 1-bit panel. */
static void blit_mask_dither(kso_canvas_t *c, int x, int y, int w, int h,
                             const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) {
                dither_px(c, x + i, y + j, level);
            }
        }
    }
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return ease_in(t * 2) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Elapsed ms -> fixed-point progress [0,256] over duration_ms. */
static int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

/* Ms since the last press; "no press yet" reads as a very large age. */
static uint32_t press_age_ms(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
}

/* Original 48x48 cratered moon, row-major MSB-first 1bpp; holes are craters. */
static const uint8_t DC_MOON[288] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x1F, 0xF8, 0x00, 0x00,
    0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x03, 0xFF, 0xFF, 0xC0, 0x00,
    0x00, 0x0F, 0xFF, 0xFF, 0xF0, 0x00,
    0x00, 0x3F, 0xFF, 0xFF, 0xFC, 0x00,
    0x00, 0x7F, 0xFF, 0xFF, 0xFE, 0x00,
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,
    0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x80,
    0x03, 0xFF, 0xFF, 0xFF, 0xFF, 0xC0,
    0x07, 0xFF, 0xFF, 0xFF, 0xFF, 0xE0,
    0x07, 0xFE, 0xFF, 0xFF, 0x7F, 0xE0,
    0x0F, 0xF8, 0x3F, 0xFC, 0x1F, 0xF0,
    0x0F, 0xF0, 0x1F, 0xFC, 0x1F, 0xF0,
    0x1F, 0xF0, 0x1F, 0xF8, 0x0F, 0xF8,
    0x1F, 0xE0, 0x0F, 0xFC, 0x1F, 0xF8,
    0x3F, 0xF0, 0x1F, 0xFC, 0x1F, 0xFC,
    0x3F, 0xF0, 0x1F, 0xFF, 0x7F, 0xFC,
    0x3F, 0xF8, 0x3F, 0xFF, 0xFF, 0xFC,
    0x7F, 0xFE, 0xFF, 0xFF, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0xBF, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0x1F, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFE, 0x0F, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0x1F, 0xFF, 0xFE,
    0x7F, 0xFF, 0xFF, 0xBF, 0xBF, 0xFE,
    0x7F, 0xFF, 0xFF, 0xFC, 0x07, 0xFE,
    0x7F, 0xFF, 0xFF, 0xF8, 0x03, 0xFE,
    0x3F, 0xFF, 0xFF, 0xF8, 0x03, 0xFC,
    0x3F, 0xFE, 0xFF, 0xF8, 0x03, 0xFC,
    0x3F, 0xF8, 0x3F, 0xF0, 0x01, 0xFC,
    0x1F, 0xF8, 0x3F, 0xF8, 0x03, 0xF8,
    0x1F, 0xF0, 0x1F, 0xF8, 0x03, 0xF8,
    0x0F, 0xF8, 0x3F, 0xF8, 0x03, 0xF0,
    0x0F, 0xF8, 0x3F, 0xFC, 0x07, 0xF0,
    0x07, 0xFE, 0xFF, 0xFF, 0xBF, 0xE0,
    0x07, 0xFF, 0xFE, 0xFF, 0xFF, 0xE0,
    0x03, 0xFF, 0xFC, 0x7F, 0xFF, 0xC0,
    0x01, 0xFF, 0xF8, 0x3F, 0xFF, 0x80,
    0x00, 0xFF, 0xFC, 0x7F, 0xFF, 0x00,
    0x00, 0x7F, 0xFE, 0xFF, 0xFE, 0x00,
    0x00, 0x3F, 0xFF, 0xFF, 0xFC, 0x00,
    0x00, 0x0F, 0xFF, 0xFF, 0xF0, 0x00,
    0x00, 0x03, 0xFF, 0xFF, 0xC0, 0x00,
    0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
    0x00, 0x00, 0x1F, 0xF8, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

/* Original 11x10 covered carrier: arched cover, body, chassis, two wheels. */
static const uint8_t DC_CARRIER[20] = {
    0x0E, 0x00, /* ....###.... */
    0x3F, 0x80, /* ..#######.. */
    0x7F, 0xC0, /* .#########. */
    0xFF, 0xE0, /* ########### */
    0xFF, 0xE0, /* ########### */
    0xC0, 0x60, /* ##.......## */
    0xC0, 0x60, /* ##.......## */
    0xFF, 0xE0, /* ########### */
    0x60, 0xC0, /* .##.....##. */
    0x71, 0xC0  /* .###...###. */
};

/* Original 12x12 cargo silhouettes and their boundary-only outlines. */
static const uint8_t DC_WATER[24] = {
    0x06, 0x00, /* .....##..... */
    0x0F, 0x00, /* ....####.... */
    0x0F, 0x00, /* ....####.... */
    0x1F, 0x80, /* ...######... */
    0x3F, 0xC0, /* ..########.. */
    0x7F, 0xE0, /* .##########. */
    0x7F, 0xE0, /* .##########. */
    0x7F, 0xE0, /* .##########. */
    0x7F, 0xE0, /* .##########. */
    0x3F, 0xC0, /* ..########.. */
    0x1F, 0x80, /* ...######... */
    0x0F, 0x00  /* ....####.... */
};

static const uint8_t DC_WATER_OUTLINE[24] = {
    0x06, 0x00, /* .....##..... */
    0x09, 0x00, /* ....#..#.... */
    0x09, 0x00, /* ....#..#.... */
    0x10, 0x80, /* ...#....#... */
    0x20, 0x40, /* ..#......#.. */
    0x40, 0x20, /* .#........#. */
    0x40, 0x20, /* .#........#. */
    0x40, 0x20, /* .#........#. */
    0x40, 0x20, /* .#........#. */
    0x20, 0x40, /* ..#......#.. */
    0x10, 0x80, /* ...#....#... */
    0x0F, 0x00  /* ....####.... */
};

static const uint8_t DC_SPICE[24] = {
    0x30, 0xC0, /* ..##....##.. */
    0x39, 0xC0, /* ..###..###.. */
    0x1F, 0x80, /* ...######... */
    0x0F, 0x00, /* ....####.... */
    0x3F, 0xC0, /* ..########.. */
    0x7F, 0xE0, /* .##########. */
    0xFF, 0xF0, /* ############ */
    0xFF, 0xF0, /* ############ */
    0xFF, 0xF0, /* ############ */
    0xFF, 0xF0, /* ############ */
    0x7F, 0xE0, /* .##########. */
    0x3F, 0xC0  /* ..########.. */
};

static const uint8_t DC_SPICE_OUTLINE[24] = {
    0x30, 0xC0, /* ..##....##.. */
    0x29, 0x40, /* ..#.#..#.#.. */
    0x16, 0x80, /* ...#.##.#... */
    0x09, 0x00, /* ....#..#.... */
    0x30, 0xC0, /* ..##....##.. */
    0x40, 0x20, /* .#........#. */
    0x80, 0x10, /* #..........# */
    0x80, 0x10, /* #..........# */
    0x80, 0x10, /* #..........# */
    0x80, 0x10, /* #..........# */
    0x40, 0x20, /* .#........#. */
    0x3F, 0xC0  /* ..########.. */
};

static const uint8_t DC_CREW[24] = {
    0x0F, 0x00, /* ....####.... */
    0x1F, 0x80, /* ...######... */
    0x3F, 0xC0, /* ..########.. */
    0x3F, 0xC0, /* ..########.. */
    0x1F, 0x80, /* ...######... */
    0x0F, 0x00, /* ....####.... */
    0x1F, 0x80, /* ...######... */
    0x3F, 0xC0, /* ..########.. */
    0x7F, 0xE0, /* .##########. */
    0xFF, 0xF0, /* ############ */
    0xFF, 0xF0, /* ############ */
    0xFF, 0xF0  /* ############ */
};

static const uint8_t DC_CREW_OUTLINE[24] = {
    0x0F, 0x00, /* ....####.... */
    0x10, 0x80, /* ...#....#... */
    0x20, 0x40, /* ..#......#.. */
    0x20, 0x40, /* ..#......#.. */
    0x10, 0x80, /* ...#....#... */
    0x09, 0x00, /* ....#..#.... */
    0x10, 0x80, /* ...#....#... */
    0x20, 0x40, /* ..#......#.. */
    0x40, 0x20, /* .#........#. */
    0x80, 0x10, /* #..........# */
    0x80, 0x10, /* #..........# */
    0xFF, 0xF0  /* ############ */
};

static const uint8_t DC_STARS[9][2] = {
    {3, 20}, {15, 20}, {28, 22}, {45, 19}, {60, 23},
    {2, 42}, {61, 48}, {4, 64}, {60, 68}
};

static const char DC_SEAL_LABELS[4] = {'N', 'C', 'S', 'W'};

static uint32_t dc_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* Fixed-point activity envelope: eased 100ms attack, eased 400ms release,
 * quiet at both ends of the 2000ms recent-press window. */
static int typing_activity(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || age >= DC_RECENT_MS) return 0;
    if (age < 100u) return (ease_out(progress256(age, 100u)) * 4) / 256;
    if (age > DC_RECENT_MS - 400u) {
        return (ease_in(progress256(DC_RECENT_MS - age, 400u)) * 4) / 256;
    }
    return 4;
}

/* Per-press horizontal sway of the caravan: out and home again on a
 * symmetric ease_in_out shape across the 2000ms window (a reposition,
 * not a loop), so typing reads as a deliberate lean, not a vibration. */
static int press_sway(uint32_t age) {
    if (age >= DC_RECENT_MS) return 0;
    int p = progress256(age, DC_RECENT_MS);
    int tri = p < 128 ? p * 2 : (256 - p) * 2;
    return (ease_in_out(tri) * 2) / 256;
}

/* Hop envelope for one carrier: 100ms anticipation dip (1px down), then a
 * 400ms parabolic arc (sine half-period, 3px up) that lands back at zero.
 * Returns the y offset; positive is down. */
static int hop_offset(uint32_t age, uint32_t delay) {
    if (age < delay || age >= delay + DC_HOP_MS) return 0;
    uint32_t t = age - delay;
    if (t < 100u) return 1;  /* anticipation dip */
    int p = progress256(t - 100u, 400u);
    return -(kso_sin32((uint32_t)(p / 16)) * 3) / 127;
}

static int ridge_y(int x, int base, int amp, uint32_t phase, int slope) {
    int wave = (kso_sin32(phase + (uint32_t)x / 5u) * amp) / 127;
    return base + wave + (x - 32) * slope / 32;
}

/* Clear each nearer dune over the last; the front ridge carries a lit band. */
static void dune_layer(kso_canvas_t *c, int base, int amp, uint32_t phase,
                       int slope, uint32_t seed, bool shadow_band) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = ridge_y(x, base, amp, phase, slope);
        kso_vline(c, x, y, (int)KSO_HEIGHT - y, false);
        kso_px(c, x, y, true);
        if (shadow_band) kso_vline(c, x, y + 1, 6, true);
    }
    for (int i = 0; i < 16; i++) {
        uint32_t h = dc_hash((uint32_t)i * 31u + seed);
        int x = (int)(((uint32_t)i * 13u + seed) & 63u);
        int y = ridge_y(x, base, amp, phase, slope);
        int spread = shadow_band ? 8 : 4;
        y += shadow_band ? 9 : 3;
        y += (int)(h & (uint32_t)(spread - 1));
        int len = shadow_band ? 1 : 2 + (int)((h >> 2) & 1u);
        kso_hline(c, x, y, len, true);
    }
}

/* TEXTURE layer: the two bright stars twinkle on a slow 3200ms sine at
 * Bayer density; the small stars and the moon hold still as anchors. */
static void draw_stars(kso_canvas_t *c, uint32_t now_ms) {
    for (int i = 0; i < 9; i++) {
        int x = DC_STARS[i][0];
        int y = DC_STARS[i][1];
        if (i == 1 || i == 6) {
            int level = 8 + (kso_sin32(now_ms / 100u + (uint32_t)i * 7u) * 8) / 127;
            dither_px(c, x, y, level);
            dither_px(c, x - 1, y, level);
            dither_px(c, x + 1, y, level);
            dither_px(c, x, y - 1, level);
            dither_px(c, x, y + 1, level);
        } else {
            kso_px(c, x, y, true);
        }
    }
}

static void draw_caravan(kso_canvas_t *c, const kso_state_t *s) {
    int xs[3];
    int ys[3];
    int ground[3];
    uint32_t age = press_age_ms(s);
    int activity = typing_activity(s);
    int slow = (kso_sin32(s->now_ms / 300u) * 7) / 127;  /* 9600ms drift */
    int base_x = 11 + slow + press_sway(age) + activity / 2;

    for (int i = 0; i < 3; i++) {
        /* HERO: the lead carrier hops first; trailers follow on a 100ms
         * stagger (grouped-element rhythm, 200ms total, under the 500ms
         * cap). Each hop is a 100ms anticipation dip plus a 400ms arc. */
        uint32_t delay = (uint32_t)i * DC_STAGGER_MS;
        int hop = hop_offset(age, delay);
        uint32_t bob_phase = s->now_ms / 100u + (uint32_t)i * 4u;
        int bob = (kso_sin32(bob_phase) * 2) / 127;
        xs[i] = base_x + i * 15;
        ground[i] = ridge_y(xs[i] + 5, DC_FRONT_BASE, DC_FRONT_AMP,
                            DC_FRONT_PHASE, DC_FRONT_SLOPE);
        ys[i] = ground[i] - 10 + bob + hop;
    }

    /* Short tow links make the three independent masks read as one caravan. */
    for (int i = 0; i < 2; i++) {
        kso_line(c, xs[i] + 10, ys[i] + 6, xs[i + 1], ys[i + 1] + 6, true);
    }

    /* Dark shadows are cut out of the lit front-dune band. They drift on a
     * slow sine and repeat each carrier's hop lagged by 1 frame (100ms),
     * so trailing elements settle after the hero (follow-through). */
    for (int i = 0; i < 3; i++) {
        uint32_t phase = s->now_ms / 400u + (uint32_t)i * 5u;
        int lag_hop = hop_offset(age, (uint32_t)i * DC_STAGGER_MS + 100u);
        int dx = 14 + (kso_sin32(phase) * 10) / 127 + lag_hop * 2;
        int dy = 2 + (kso_sin32(s->now_ms / 500u + 8u +
                               (uint32_t)i * 3u) * 2) / 127;
        int sx = xs[i] + 5;
        kso_line(c, sx, ground[i] + 1, sx + dx, ground[i] + 1 + dy, false);
    }

    for (int i = 0; i < 3; i++) {
        kso_blit_mask(c, xs[i], ys[i], 11, 10, DC_CARRIER, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "MOONLIT", true);
    kso_draw_text_centered(c, 32, 10, "CARAVAN", true);
    kso_blit_mask(c, 8, 28, 48, 48, DC_MOON, true);
    draw_stars(c, s->now_ms);

    dune_layer(c, 81, 4, 2u, 1, 7u, false);
    dune_layer(c, 94, 4, 11u, -1, 23u, false);
    dune_layer(c, DC_FRONT_BASE, DC_FRONT_AMP, DC_FRONT_PHASE,
               DC_FRONT_SLOPE, 41u, true);
    draw_caravan(c, s);
}

static int cargo_level(uint32_t presses) {
    uint32_t level = presses / 6u;
    return level > 12u ? 12 : (int)level;
}

static void draw_level(kso_canvas_t *c, int right_x, int y, int level) {
    char text[3];
    if (level >= 10) {
        text[0] = '1';
        text[1] = (char)('0' + (level - 10));
        text[2] = '\0';
    } else {
        text[0] = (char)('0' + level);
        text[1] = '\0';
    }
    kso_draw_text(c, right_x - kso_text_width(text), y, text, true);
}

/* SUPPORT layer: the newest filled row of each cargo silhouette fades in
 * with a 200ms Bayer ramp after a press; the rest of the manifest holds
 * still (restraint: no overshoot on telemetry). */
static void cargo_row(kso_canvas_t *c, int y, const char *label,
                      const uint8_t *mask, const uint8_t *outline,
                      uint32_t presses, uint32_t age) {
    int level = cargo_level(presses);
    kso_blit_mask(c, 3, y, 12, 12, outline, true);
    for (int row = 12 - level; row < 12; row++) {
        if (row == 12 - level && level > 0 && age < 200u) {
            int row_level = 8 + (ease_out(progress256(age, 200u)) * 8) / 256;
            blit_mask_dither(c, 3, y + row, 12, 1, mask + row * 2, row_level);
        } else {
            kso_blit_mask(c, 3, y + row, 12, 1, mask + row * 2, true);
        }
    }
    kso_draw_text(c, 18, y + 2, label, true);
    draw_level(c, 59, y + 2, level);
    for (int i = 0; i < 6; i++) {
        int x = 18 + i * 7;
        if (i * 2 < level) kso_fill_rect(c, x, y + 10, 5, 2, true);
        else kso_hline(c, x, y + 11, 5, true);
    }
}

static void draw_seal(kso_canvas_t *c, int x, int y, bool active,
                      char label, uint32_t phase) {
    if (active) kso_fill_round_rect(c, x, y, 12, 12, 3, true);
    else kso_round_rect(c, x, y, 12, 12, 3, true);
    kso_draw_char(c, x + 3, y + 2, label, !active);
    if (active) {
        /* Support sparkle: Bayer-dithered on a slow sine, not binary. */
        int level = 8 + (kso_sin32(phase) * 8) / 127;
        dither_px(c, x + 5, y - 2, level);
        dither_px(c, x + 5, y + 13, level);
        dither_px(c, x - 2, y + 5, level);
        dither_px(c, x + 13, y + 5, level);
    }
}

static void draw_seals(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 82, "SEALS", true);
    for (int i = 0; i < 4; i++) {
        bool active = (s->locks & (uint8_t)(1u << i)) != 0u;
        uint32_t phase = s->now_ms / 200u + (uint32_t)i * 5u;
        draw_seal(c, 2 + i * 15, 91, active, DC_SEAL_LABELS[i], phase);
    }
}

static void draw_radio(kso_canvas_t *c, const kso_state_t *s) {
    const char *message = s->last_key[0] ? s->last_key : "QUIET";
    int activity = typing_activity(s);
    kso_round_rect(c, 1, 105, 62, 22, 2, true);
    kso_draw_text(c, 4, 107, "RADIO", true);
    for (int i = 0; i < 3; i++) {
        int wave = (kso_sin32(s->now_ms / 200u + (uint32_t)i * 5u) + 127) / 85;
        int h = 2 + wave + activity / 2;
        kso_vline(c, 48 + i * 4, 113 - h, h, true);
    }
    kso_hline(c, 3, 115, 58, true);
    kso_draw_marquee_centered(c, 4, 56, 118, message, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *route = s->layer_name[0] ? s->layer_name : "BASE";
    uint32_t age = press_age_ms(s);
    kso_draw_text_centered(c, 32, 1, "MANIFEST", true);
    kso_hline(c, 2, 9, 60, true);
    kso_draw_text(c, 2, 12, "ROUTE", true);
    kso_draw_marquee_centered(c, 2, 60, 20, route, s->now_ms, true);

    /* A bright bead travels along the route rule throughout the night. */
    kso_hline(c, 2, 29, 60, true);
    int marker = 32 + (kso_sin32(s->now_ms / 200u) * 28) / 127;
    kso_fill_rect(c, marker - 1, 28, 3, 3, true);

    cargo_row(c, 33, "WATER", DC_WATER, DC_WATER_OUTLINE, s->left_presses, age);
    cargo_row(c, 50, "SPICE", DC_SPICE, DC_SPICE_OUTLINE, s->right_presses, age);
    cargo_row(c, 67, "CREW", DC_CREW, DC_CREW_OUTLINE,
              s->left_presses + s->right_presses, age);
    draw_seals(c, s);
    draw_radio(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
