// Animation: always
/*
 * PoC 225 — "Moonlit Caravan" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. This original Dune-homage night scene is
 * stateless and deterministic from now_ms plus the state snapshot. A slow
 * sine carries the idle caravan; a recent-press envelope adds a faster sine
 * whose reach follows WPM. All artwork is original geometric pixel work.
 *
 * Left:  a fixed cratered moon mask, sparse fixed stars, three dune contours,
 *        three tiny covered carriers, and long shadows sliding over the
 *        moonlit front ridge. Typing quickens the caravan; idle stays quiet.
 * Right: a caravan manifest. Water, spice, and crew silhouettes fill from
 *        press counters, the layer name is the route, lock bits are warning
 *        seals, and the last key is a clipped radio message.
 */
#include "oled_canvas.h"

#define DC_RECENT_MS 1800u
#define DC_FRONT_BASE 107
#define DC_FRONT_AMP 4
#define DC_FRONT_PHASE 21u
#define DC_FRONT_SLOPE 1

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

/* Fixed-point activity envelope: quiet at both ends of the recent-press window. */
static int typing_activity(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || age >= DC_RECENT_MS) return 0;
    if (age < 150u) return (int)(age * 4u / 150u);
    if (age > 1500u) return (int)((DC_RECENT_MS - age) * 4u / 300u);
    return 4;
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

static void draw_stars(kso_canvas_t *c) {
    for (int i = 0; i < 9; i++) {
        int x = DC_STARS[i][0];
        int y = DC_STARS[i][1];
        kso_px(c, x, y, true);
        if (i == 1 || i == 6) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

static void draw_caravan(kso_canvas_t *c, const kso_state_t *s) {
    int xs[3];
    int ys[3];
    int ground[3];
    int activity = typing_activity(s);
    int wpm = s->wpm > 120u ? 120 : (int)s->wpm;
    int fast_amp = activity * (2 + wpm / 60) / 4;
    int slow = (kso_sin32(s->now_ms / 240u) * 7) / 127;
    int fast = (kso_sin32(s->now_ms / 45u) * fast_amp) / 127;
    int base_x = 11 + slow + fast;

    for (int i = 0; i < 3; i++) {
        uint32_t bob_phase = s->now_ms / 130u + (uint32_t)i * 4u;
        int bob = (kso_sin32(bob_phase) * 2) / 127;
        xs[i] = base_x + i * 15;
        ground[i] = ridge_y(xs[i] + 5, DC_FRONT_BASE, DC_FRONT_AMP,
                            DC_FRONT_PHASE, DC_FRONT_SLOPE);
        ys[i] = ground[i] - 10 + bob;
    }

    /* Short tow links make the three independent masks read as one caravan. */
    for (int i = 0; i < 2; i++) {
        kso_line(c, xs[i] + 10, ys[i] + 6, xs[i + 1], ys[i + 1] + 6, true);
    }

    /* Dark shadows are cut out of the lit front-dune band. */
    for (int i = 0; i < 3; i++) {
        uint32_t phase = s->now_ms / 360u + (uint32_t)i * 5u;
        int dx = 14 + (kso_sin32(phase) * 10) / 127;
        int dy = 2 + (kso_sin32(s->now_ms / 480u + 8u +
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
    draw_stars(c);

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

static void cargo_row(kso_canvas_t *c, int y, const char *label,
                      const uint8_t *mask, const uint8_t *outline,
                      uint32_t presses) {
    int level = cargo_level(presses);
    kso_blit_mask(c, 3, y, 12, 12, outline, true);
    for (int row = 12 - level; row < 12; row++) {
        kso_blit_mask(c, 3, y + row, 12, 1, mask + row * 2, true);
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
    if (active && kso_sin32(phase) > 0) {
        kso_px(c, x + 5, y - 2, true);
        kso_px(c, x + 5, y + 13, true);
        kso_px(c, x - 2, y + 5, true);
        kso_px(c, x + 13, y + 5, true);
    }
}

static void draw_seals(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 82, "SEALS", true);
    for (int i = 0; i < 4; i++) {
        bool active = (s->locks & (uint8_t)(1u << i)) != 0u;
        uint32_t phase = s->now_ms / 160u + (uint32_t)i * 5u;
        draw_seal(c, 2 + i * 15, 91, active, DC_SEAL_LABELS[i], phase);
    }
}

static void draw_radio(kso_canvas_t *c, const kso_state_t *s) {
    const char *message = s->last_key[0] ? s->last_key : "QUIET";
    int activity = typing_activity(s);
    kso_round_rect(c, 1, 105, 62, 22, 2, true);
    kso_draw_text(c, 4, 107, "RADIO", true);
    for (int i = 0; i < 3; i++) {
        int wave = (kso_sin32(s->now_ms / 170u + (uint32_t)i * 5u) + 127) / 85;
        int h = 2 + wave + activity / 2;
        kso_vline(c, 48 + i * 4, 113 - h, h, true);
    }
    kso_hline(c, 3, 115, 58, true);
    kso_draw_marquee_centered(c, 4, 56, 118, message, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *route = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 1, "MANIFEST", true);
    kso_hline(c, 2, 9, 60, true);
    kso_draw_text(c, 2, 12, "ROUTE", true);
    kso_draw_marquee_centered(c, 2, 60, 20, route, s->now_ms, true);

    /* A bright bead travels along the route rule throughout the night. */
    kso_hline(c, 2, 29, 60, true);
    int marker = 32 + (kso_sin32(s->now_ms / 200u) * 28) / 127;
    kso_fill_rect(c, marker - 1, 28, 3, 3, true);

    cargo_row(c, 33, "WATER", DC_WATER, DC_WATER_OUTLINE, s->left_presses);
    cargo_row(c, 50, "SPICE", DC_SPICE, DC_SPICE_OUTLINE, s->right_presses);
    cargo_row(c, 67, "CREW", DC_CREW, DC_CREW_OUTLINE,
              s->left_presses + s->right_presses);
    draw_seals(c, s);
    draw_radio(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
