// Animation: always
/*
 * PoC 54 — "Binary Sunset" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a stateless 30 s twin-sun descent, with wind and cape motion
 * derived only from now_ms and WPM.  The scene is an original geometric
 * homage to the binary-sunset trope, not a reproduced character or sprite.
 *
 * Left:  wide shot — ordered-dither sky bands, two filled suns sinking behind
 *        a jagged ridge, a tiny hooded traveler, and wind-blown sand.
 * Right: rear close-up — a large cloaked silhouette with a sine-waved hem,
 *        two small suns above the horizon, and drifting desert streaks.
 *        Higher WPM increases both the cape amplitude and the sand speed.
 *
 * Motion: ease-in-out on the sun descent (slow at zenith, fastest mid-sky,
 * decelerating into the ridge — atmospheric refraction feel). Hero = twin
 * sun descent (the one continuous event). Support = traveler cape/hem sine
 * waves with 100ms gust anticipation (cape pulls back 1px before each gust
 * peak). Texture = sky Bayer dither bands + drifting sand streaks (already
 * ordered-dithered via SKY_BAYER). All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define SUN_CYCLE_MS 30000u
#define RIDGE_SEGMENTS 8

/* ---- Motion utilities (MOTION_SPEC.md): easing ---- */

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int s = kso_sin32((uint32_t)((t * 16) / 256 + 24)); /* -127..127 */
    return (s + 127) * 256 / 254;
}

/* Ordered 4x4 dither; alternating bands also use a checkerboard mask. */
static const uint8_t SKY_BAYER[4][4] = {
    {0u, 8u, 2u, 10u},
    {12u, 4u, 14u, 6u},
    {3u, 11u, 1u, 9u},
    {15u, 7u, 13u, 5u}
};
static const uint8_t SKY_DENSITY[8] = {1u, 1u, 2u, 2u, 3u, 4u, 5u, 6u};

/* Points at x = 0, 8, ..., 64; the last point closes the polyline. */
static const int8_t RIDGE_Y[RIDGE_SEGMENTS + 1] = {
    84, 79, 83, 78, 85, 80, 84, 79, 83
};

/* Original 8x13 hooded traveler mask, row-major and MSB-first. */
static const uint8_t SMALL_TRAVELER[13] = {
    0x18u, /* ...##... */
    0x3Cu, /* ..####.. */
    0x3Cu, /* ..####.. */
    0x18u, /* ...##... */
    0x3Cu, /* ..####.. */
    0x7Eu, /* .######. */
    0x7Eu, /* .######. */
    0x5Au, /* .#.##.#. */
    0x4Eu, /* .#..###. */
    0x1Cu, /* ...###.. */
    0x18u, /* ...##... */
    0x24u, /* ..#..#.. */
    0x42u  /* .#....#. */
};

/* WPM is the wind control: zero is a calm desert, high WPM is a gust. */
static int wind_level(const kso_state_t *s) {
    int level = (int)(s->wpm / 14u);
    if (level > 7) level = 7;
    return level;
}

/* Row-banded ordered dither, with checkerboard density in alternate bands. */
static void draw_sky(kso_canvas_t *c, int bottom, int variant) {
    for (int y = 0; y < bottom; y++) {
        int band = y * 8 / bottom;
        int density = SKY_DENSITY[(band + variant) & 7];
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            bool on = SKY_BAYER[y & 3][x & 3] < (uint8_t)density;
            if ((y & 4) == 0 && ((x + y) & 1) != 0) on = false;
            if (on) kso_px(c, x, y, true);
        }
    }
}

/* A dark one-pixel halo keeps a filled sun distinct from the dither. */
static void draw_sun(kso_canvas_t *c, int cx, int cy, int radius) {
    kso_fill_circle(c, cx, cy, radius + 1, false);
    kso_fill_circle(c, cx, cy, radius, true);
}

/* Linear interpolation along the left ridge polyline. */
static int ridge_at(int x) {
    if (x < 0) x = 0;
    if (x >= (int)KSO_WIDTH) x = (int)KSO_WIDTH - 1;
    int segment = x / 8;
    int offset = x - segment * 8;
    int y0 = RIDGE_Y[segment];
    int y1 = RIDGE_Y[segment + 1];
    return y0 + (y1 - y0) * offset / 8;
}

/* Clear the foreground so the suns are genuinely occluded by the ridge. */
static void clear_left_ground(kso_canvas_t *c) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int top = ridge_at(x);
        kso_vline(c, x, top, (int)KSO_HEIGHT - top, false);
    }
    for (int i = 0; i < RIDGE_SEGMENTS; i++) {
        kso_line(c, i * 8, RIDGE_Y[i], (i + 1) * 8, RIDGE_Y[i + 1], true);
    }
}

/* Sparse static grains plus deterministic, WPM-driven drifting streaks. */
static void draw_ground_texture(kso_canvas_t *c, int top, uint32_t now_ms,
                                int wind, int streak_count) {
    int height = (int)KSO_HEIGHT - top;
    for (int y = top; y < (int)KSO_HEIGHT; y += 4) {
        for (int x = y & 1; x < (int)KSO_WIDTH; x += 3) {
            uint32_t h = (uint32_t)x * 2654435761u + (uint32_t)y * 97u;
            if ((h >> 24) < 72u) kso_px(c, x, y, true);
        }
    }

    uint32_t speed = (uint32_t)(110 - wind * 9);
    uint32_t drift = now_ms / speed;
    for (int i = 0; i < streak_count; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 97u;
        uint32_t travel = drift * (1u + (uint32_t)(i % 3));
        int x = (int)((h + travel) % 84u) - 10;
        int y = top + (int)((h >> 8) % (uint32_t)height);
        int len = 2 + (int)((h >> 16) & 3u) + wind / 2;
        int wave = (kso_sin32(now_ms / 170u + (uint32_t)i * 3u) *
                    (1 + wind / 2)) / 127;
        kso_line(c, x, y, x + len, y + wave, true);
        if (wind >= 5) kso_px(c, x + len + 2, y + wave, true);
    }
}

/* A small original mask plus a separate cape makes the tiny figure alive.
 * Motion: 100ms gust anticipation — the cape pulls back 1px just before each
 * sine gust peak, then whips forward (follow-through on the trailing edge). */
static void draw_small_traveler(kso_canvas_t *c, const kso_state_t *s, int wind) {
    int ground = ridge_at(32);
    int y = ground - 13;
    kso_blit_mask(c, 28, y, 8, 13, SMALL_TRAVELER, true);

    uint32_t gust_phase = s->now_ms / 150u;
    int gust = (kso_sin32(gust_phase) * (2 + wind)) / 127;
    /* Anticipation: when the sine approaches its peak, pull back 1px first. */
    int antic = (kso_sin32(gust_phase + 2u) > 100 && kso_sin32(gust_phase) <= 100)
        ? -1 : 0;
    int cape_x = 43 + gust + antic;
    kso_line(c, 35, y + 5, cape_x, ground - 4, true);
    kso_line(c, 35, y + 8, cape_x + 2, ground - 1, true);
    kso_px(c, 29, ground, true);
    kso_px(c, 34, ground, true);
}

/* Hem wave is shared by the cape fill and its dark tailoring folds. */
static int cape_hem(int x, uint32_t now_ms, int wind) {
    int ax = x < 0 ? -x : x;
    int amplitude = 2 + wind;
    int wave = (kso_sin32(now_ms / 135u + (uint32_t)(x + 32) * 2u) *
                amplitude) / 127;
    return 109 + ax / 5 + wave;
}

/* Rear-view geometric cloak: no face, insignia, or borrowed character art. */
static void draw_large_traveler(kso_canvas_t *c, const kso_state_t *s, int wind) {
    int gust = (kso_sin32(s->now_ms / 210u + 5u) * (1 + wind)) / 127;

    /* Each column has its own phase; gust shifts the free edge sideways. */
    for (int x = -25; x <= 25; x++) {
        int ax = x < 0 ? -x : x;
        int shift = gust * (x + 25) / 25;
        int top = 59 + ax / 4;
        int hem = cape_hem(x, s->now_ms, wind);
        kso_vline(c, 32 + x + shift, top, hem - top + 1, true);
    }

    /* Shoulders, neck, and hood sit over the cape's gathered top edge. */
    kso_fill_round_rect(c, 17, 55, 31, 16, 7, true);
    kso_fill_rect(c, 26, 48, 13, 13, true);
    kso_fill_circle(c, 32, 42, 11, true);

    /* Dark seam and folds keep the large light shape readable as cloth. */
    kso_line(c, 24, 51, 29, 55, false);
    kso_line(c, 40, 51, 35, 55, false);
    kso_line(c, 27, 58, 38, 58, false);
    for (int i = -2; i <= 2; i++) {
        int x = i * 8;
        int shift = gust * (x + 25) / 25;
        int hem = cape_hem(x, s->now_ms, wind);
        kso_line(c, 32 + i * 2, 64, 32 + x + shift, hem - 2, false);
    }
}

static void draw_wind_meter(kso_canvas_t *c, int x, int y, int wind) {
    kso_draw_text(c, x, y, "WIND", true);
    int bx = x + 28;
    kso_rect(c, bx, y - 1, 33, 9, true);
    for (int i = 0; i < 8; i++) {
        if (i <= wind) kso_fill_rect(c, bx + 2 + i * 4, y + 2, 2, 4, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int wind = wind_level(s);
    uint32_t phase = s->now_ms % SUN_CYCLE_MS;
    /* Ease-in-out on descent: slow at zenith, fastest mid-sky, decelerating
     * into the ridge — reads as atmospheric drag rather than linear slide. */
    int progress = (int)(phase * 256u / SUN_CYCLE_MS);
    int eased = ease_in_out(progress);
    int sun_y = 78 + (eased * 28) / 256;

    draw_sky(c, 88, 0);
    draw_sun(c, 17, sun_y, 10);
    draw_sun(c, 45, sun_y + 4, 8);
    clear_left_ground(c);
    draw_ground_texture(c, 90, s->now_ms, wind, 12);
    /* Redraw the ridge after grains so its silhouette stays crisp. */
    for (int i = 0; i < RIDGE_SEGMENTS; i++) {
        kso_line(c, i * 8, RIDGE_Y[i], (i + 1) * 8, RIDGE_Y[i + 1], true);
    }
    draw_small_traveler(c, s, wind);

    kso_draw_text_centered(c, 32, 2, "BINARY", true);
    kso_draw_text_centered(c, 32, 10, "SUNSET", true);
    draw_wind_meter(c, 2, 118, wind);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int wind = wind_level(s);
    draw_sky(c, 76, 2);

    /* Small, fixed suns stay above the close-up horizon. */
    draw_sun(c, 13, 27, 5);
    draw_sun(c, 51, 33, 4);

    kso_fill_rect(c, 0, 76, (int)KSO_WIDTH, (int)KSO_HEIGHT - 76, false);
    kso_hline(c, 0, 76, (int)KSO_WIDTH, true);
    for (int x = 0; x < (int)KSO_WIDTH; x += 8) {
        int peak = 73 + x % 3;
        kso_line(c, x, 76, x + 4, peak, true);
        kso_line(c, x + 4, peak, x + 8, 76, true);
    }
    draw_ground_texture(c, 84, s->now_ms, wind, 16);
    draw_large_traveler(c, s, wind);

    kso_draw_text_centered(c, 32, 2, "TWIN SUNS", true);
    draw_wind_meter(c, 2, 12, wind);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
