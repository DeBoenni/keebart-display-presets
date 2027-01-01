// Animation: always
/*
 * PoC 54 — "Capital Ship" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. Every frame is stateless and deterministic
 * from now_ms and the state snapshot. Original geometric masks evoke a space-
 * opera capital ship without reproducing a film sprite or character design.
 *
 * Left:  a 40x50 dagger hull cruises through a hashed starfield, with a raised
 *        stepped bridge, dashed deck seams, and hashed running lights. Three
 *        tiny escort dots cross the lower half on slow sine paths.
 * Right: a hull-surface pan scrolls hashed rows of greeble rectangles past
 *        fixed rails. The registry marquee shows layer_name as the ship name;
 *        FLEET STATUS and a fixed-width VEL/WPM readout report velocity.
 *
 * Motion: ease-in-out on escort crossings (accelerate in, decelerate out)
 * with perpendicular sine arcs so escorts curve rather than slide straight.
 * Hero = capital ship hull (slow sine drift + bob, the dominant mass).
 * Support = three escort dots (eased arcs, staggered phases). Texture =
 * starfield with Bayer-dithered twinkle (stars fade via ordered dither
 * rather than binary blink). All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define SHIP_W 40
#define SHIP_H 50
#define PAN_Y 24
#define PAN_H 70
#define PAN_ROW_H 16u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int s = kso_sin32((uint32_t)((t * 16) / 256 + 24)); /* -127..127 */
    return (s + 127) * 256 / 254;
}

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Deterministic unsigned hash for stars, light phases, and hull greebles. */
static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    n ^= n >> 16;
    return n;
}

/* Original 40x50 long-triangle hull, row-major MSB-first 1bpp. The widening
 * nose, flat mid-body, and forked rear notch are geometric, not film art. */
static const uint8_t HULL_MASK[SHIP_W * SHIP_H / 8] = {
    0x00, 0x00, 0x18, 0x00, 0x00, /* 00 */
    0x00, 0x00, 0x18, 0x00, 0x00, /* 01 */
    0x00, 0x00, 0x18, 0x00, 0x00, /* 02 */
    0x00, 0x00, 0x3C, 0x00, 0x00, /* 03 */
    0x00, 0x00, 0x3C, 0x00, 0x00, /* 04 */
    0x00, 0x00, 0x7E, 0x00, 0x00, /* 05 */
    0x00, 0x00, 0x7E, 0x00, 0x00, /* 06 */
    0x00, 0x00, 0xFF, 0x00, 0x00, /* 07 */
    0x00, 0x00, 0xFF, 0x00, 0x00, /* 08 */
    0x00, 0x01, 0xFF, 0x80, 0x00, /* 09 */
    0x00, 0x01, 0xFF, 0x80, 0x00, /* 10 */
    0x00, 0x03, 0xFF, 0xC0, 0x00, /* 11 */
    0x00, 0x03, 0xFF, 0xC0, 0x00, /* 12 */
    0x00, 0x07, 0xFF, 0xE0, 0x00, /* 13 */
    0x00, 0x07, 0xFF, 0xE0, 0x00, /* 14 */
    0x00, 0x0F, 0xFF, 0xF0, 0x00, /* 15 */
    0x00, 0x0F, 0xFF, 0xF0, 0x00, /* 16 */
    0x00, 0x1F, 0xFF, 0xF8, 0x00, /* 17 */
    0x00, 0x1F, 0xFF, 0xF8, 0x00, /* 18 */
    0x00, 0x3F, 0xFF, 0xFC, 0x00, /* 19 */
    0x00, 0x3F, 0xFF, 0xFC, 0x00, /* 20 */
    0x00, 0x7F, 0xFF, 0xFE, 0x00, /* 21 */
    0x00, 0x7F, 0xFF, 0xFE, 0x00, /* 22 */
    0x00, 0xFF, 0xFF, 0xFF, 0x00, /* 23 */
    0x00, 0xFF, 0xFF, 0xFF, 0x00, /* 24 */
    0x01, 0xFF, 0xFF, 0xFF, 0x80, /* 25 */
    0x01, 0xFF, 0xFF, 0xFF, 0x80, /* 26 */
    0x03, 0xFF, 0xFF, 0xFF, 0xC0, /* 27 */
    0x03, 0xFF, 0xFF, 0xFF, 0xC0, /* 28 */
    0x07, 0xFF, 0xFF, 0xFF, 0xE0, /* 29 */
    0x07, 0xFF, 0xFF, 0xFF, 0xE0, /* 30 */
    0x0F, 0xFF, 0xFF, 0xFF, 0xF0, /* 31 */
    0x0F, 0xFF, 0xFF, 0xFF, 0xF0, /* 32 */
    0x1F, 0xFF, 0xFF, 0xFF, 0xF8, /* 33 */
    0x1F, 0xFF, 0xFF, 0xFF, 0xF8, /* 34 */
    0x3F, 0xFF, 0xFF, 0xFF, 0xFC, /* 35 */
    0x3F, 0xFF, 0xFF, 0xFF, 0xFC, /* 36 */
    0x7F, 0xFF, 0xFF, 0xFF, 0xFE, /* 37 */
    0x7F, 0xFF, 0xFF, 0xFF, 0xFE, /* 38 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 39 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 40 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 41 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 42 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 43 */
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* 44 */
    0xFF, 0xFF, 0xE7, 0xFF, 0xFF, /* 45 */
    0xFF, 0xFF, 0xC3, 0xFF, 0xFF, /* 46 */
    0xFF, 0xFF, 0x81, 0xFF, 0xFF, /* 47 */
    0xFF, 0xFF, 0x00, 0xFF, 0xFF, /* 48 */
    0xFF, 0xFE, 0x00, 0x7F, 0xFF  /* 49 */
};

/* Original 12x16 raised bridge: four stepped widths and a two-pixel mast. */
static const uint8_t BRIDGE_MASK[32] = {
    0x06, 0x00, 0x06, 0x00,
    0x0F, 0x00, 0x0F, 0x00, 0x0F, 0x00, 0x0F, 0x00,
    0x3F, 0xC0, 0x3F, 0xC0, 0x3F, 0xC0, 0x3F, 0xC0,
    0xFF, 0xF0, 0xFF, 0xF0, 0xFF, 0xF0,
    0xFF, 0xF0, 0xFF, 0xF0, 0xFF, 0xF0
};

/* Matches the widening portion of HULL_MASK; the full-width stern uses 20. */
static int hull_half_width(int row) {
    return row < 39 ? 1 + row * 19 / 39 : 20;
}

static void draw_starfield(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 26u; i++) {
        uint32_t h = hash32(i * 37u + 11u);
        int x = (int)((h >> 24) & 63u);
        int y = 20 + (int)((h >> 16) % 94u);
        uint32_t phase = (h >> 8) & 15u;

        /* Bayer twinkle: stars fade through ordered dither densities instead
         * of binary on/off — texture layer, subliminal ambient life. */
        uint32_t blink = (now_ms / 240u + phase) & 7u;
        int opacity = 16 - (int)(blink * 2u);
        if (opacity < 4) opacity = 4;
        if (!dither_px(x, y, opacity)) continue;
        kso_px(c, x, y, true);
        if ((h & 31u) == 0u && opacity > 12) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

static void draw_running_lights(kso_canvas_t *c, int sx, int sy, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 12u; i++) {
        int row = 6 + (int)(i >> 1) * 7;
        int half = hull_half_width(row);
        int x = (i & 1u) == 0u ? sx + 20 - half : sx + 19 + half;
        uint32_t h = hash32(i * 19u + 91u);
        uint32_t phase = (h >> 24) & 15u;
        bool on = ((now_ms / 150u + phase) & 7u) < 4u;
        kso_px(c, x, sy + row, on);
    }
}

static void draw_ship(kso_canvas_t *c, uint32_t now_ms) {
    int sx = 12 + kso_sin32(now_ms / 260u) * 9 / 127;
    int sy = 22 + kso_sin32(now_ms / 410u + 3u) * 2 / 127;

    kso_blit_mask(c, sx, sy, SHIP_W, SHIP_H, HULL_MASK, true);

    /* Dark deck seams and a central trench reveal the hull's surface. */
    for (int row = 13; row < 44; row += 10) {
        int half = hull_half_width(row);
        kso_hline(c, sx + 22 - half, sy + row, 2 * half - 4, false);
    }
    kso_fill_rect(c, sx + 19, sy + 7, 2, 18, false);

    /* Clear a dark socket, then raise the stepped bridge and its mast. */
    kso_fill_rect(c, sx + 13, sy + 27, 14, 18, false);
    kso_fill_rect(c, sx + 17, sy + 24, 6, 4, false);
    kso_vline(c, sx + 19, sy + 24, 4, true);
    kso_blit_mask(c, sx + 14, sy + 28, 12, 16, BRIDGE_MASK, true);
    kso_hline(c, sx + 18, sy + 34, 4, false);
    kso_hline(c, sx + 17, sy + 40, 6, false);

    draw_running_lights(c, sx, sy, now_ms);
}

/* Three escort dots crossing the lower half.
 * Motion: support layer — each crossing eases in-out (accelerates from the
 * edge, decelerates off the far side) with a perpendicular sine arc so the
 * path curves. Phases are staggered so only one escort moves boldly at once. */
static void draw_escorts(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 3u; i++) {
        uint32_t period = 900u + i * 250u;
        uint32_t t = (now_ms + i * 300u) % period;
        int progress = (int)(t * 256u / period);
        int eased = ease_in_out(progress);
        int span = 80;
        int raw_x = (eased * span) / 256 - 8;
        int x = i == 1u ? 71 - raw_x : raw_x;
        /* Arc: perpendicular sine offset peaks mid-crossing. */
        int arc = (kso_sin32((uint32_t)(progress * 16 / 256) + i * 5u) * 4) / 127;
        int y = 82 + (int)i * 11 + arc
                + kso_sin32(now_ms / 280u + i * 9u) * 4 / 127;
        int trail_x = i == 1u ? x + 1 : x - 1;

        kso_px(c, x, y, true);
        if (((now_ms / 120u + i) & 1u) == 0u) kso_px(c, trail_x, y, true);
    }
}

static void draw_3_digits(kso_canvas_t *c, int x, int y, uint32_t v) {
    v %= 1000u;
    kso_draw_char(c, x, y, (char)('0' + v / 100u), true);
    kso_draw_char(c, x + 6, y, (char)('0' + (v / 10u) % 10u), true);
    kso_draw_char(c, x + 12, y, (char)('0' + v % 10u), true);
}

/* World-row indices, rather than screen-row indices, seed the greebles so the
 * pattern remains continuous when the vertical scroll wraps each 16 pixels. */
static void draw_hull_pan(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t travel = now_ms / 70u;
    uint32_t first = travel / PAN_ROW_H;
    int offset = (int)(travel % PAN_ROW_H);

    for (uint32_t slot = 0u; slot < 6u; slot++) {
        uint32_t world = first + slot;
        int y = PAN_Y + (int)(slot * PAN_ROW_H) - offset;
        kso_hline(c, 5, y, 54, true);
        kso_hline(c, 1, y, 4, true);
        kso_hline(c, 59, y, 4, true);

        for (uint32_t j = 0u; j < 3u; j++) {
            uint32_t h = hash32(world * 41u + j * 173u + 7u);
            uint32_t w = 5u + (h >> 24) % 11u;
            uint32_t gh = 3u + (h >> 8) % 5u;
            int x = 6 + (int)((h >> 16) % (52u - w));
            int gy = y + 3 + (int)((h >> 4) % 3u);

            if ((h & 3u) == 0u) {
                kso_fill_rect(c, x, gy, (int)w, (int)gh, true);
                kso_hline(c, x + 1, gy + 1, (int)w - 2, false);
            } else {
                kso_rect(c, x, gy, (int)w, (int)gh, true);
            }
        }
    }

    kso_vline(c, 4, PAN_Y, PAN_H, true);
    kso_vline(c, 59, PAN_Y, PAN_H, true);

    /* Clip the scrolling surface to its viewport before drawing the HUD. */
    kso_fill_rect(c, 0, 0, 64, PAN_Y, false);
    kso_fill_rect(c, 0, PAN_Y + PAN_H, 64, 128 - PAN_Y - PAN_H, false);
    kso_hline(c, 4, PAN_Y, 56, true);
    kso_hline(c, 4, PAN_Y + PAN_H - 1, 56, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_starfield(c, s->now_ms);
    draw_ship(c, s->now_ms);
    draw_escorts(c, s->now_ms);

    kso_fill_rect(c, 0, 0, 64, 19, false);
    kso_draw_text_centered(c, 32, 2, "CAPITAL", true);
    kso_draw_text_centered(c, 32, 11, "CS-01", true);
    kso_hline(c, 8, 18, 48, true);

    kso_fill_rect(c, 0, 114, 64, 14, false);
    kso_hline(c, 2, 114, 60, true);
    kso_draw_text_centered(c, 32, 119, "3 ESCORTS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *ship_name = s->layer_name[0] != '\0' ? s->layer_name : "UNNAMED";

    draw_hull_pan(c, s->now_ms);

    kso_draw_text_centered(c, 32, 2, "REGISTRY", true);
    kso_draw_marquee_centered(c, 2, 60, 12, ship_name, s->now_ms, true);
    kso_hline(c, 2, 21, 60, true);

    kso_draw_marquee_centered(c, 0, 64, 99, "FLEET STATUS", s->now_ms, true);
    kso_hline(c, 2, 110, 60, true);
    kso_draw_text(c, 2, 116, "VEL", true);
    draw_3_digits(c, 26, 116, s->wpm);
    kso_draw_text(c, 46, 116, "WPM", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
