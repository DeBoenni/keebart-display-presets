// Animation: balanced
/*
 * PoC 54 — "Stone Burner" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s (pacing is supplied by the host). Every pixel is derived from the
 * state snapshot and now_ms; there is no persistent mutable state. Total
 * presses select one of 16 cut positions. Presses heat the newest fissure
 * segments, then age cools them through four heat levels to a cold outline.
 *
 * Left:  an original geometric handheld cutter at one corner of an irregular
 *        basalt slab, a narrow beam, a jagged fissure and hash-placed sparks.
 * Right: three basalt coupons show current, cooling and cold cuts beside an
 *        emitter schematic. WPM sets beam power, mods select focus tabs, and
 *        the last key and layer name provide short diagnostics.
 *
 * Motion: ease-out family. HERO: the beam strike — a 100 ms anticipation
 * (the cutter recoils 1 px and the beam holds as a dotted guide), then the
 * beam head travels on an ease_in_out curve and sparks lift on an eased
 * (ease_out) decelerating rise, fading through a 4x4 Bayer dither as heat
 * decays. SUPPORT: the emitter glow lags the strike by one frame
 * (follow-through); the three test coupons stagger their sparks by 100 ms
 * each. TEXTURE: rock flecks and facets hold still as the anchor. All
 * durations are multiples of 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define STONE_ROCK_N 13
#define STONE_CUT_N 16
#define STONE_MINI_N 7
#define STONE_FLECK_N 14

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
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256) + 8u); /* cos: 127 -> -127 */
    return (127 - c) * 128 / 127;
}

/* Elapsed time as 0..256 progress over a 100 ms-quantized duration. */
static inline int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0u || elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

typedef struct {
    int8_t x;
    int8_t y;
} stone_point_t;

static const stone_point_t STONE_ROCK[STONE_ROCK_N] = {
    {8, 39}, {15, 28}, {29, 22}, {44, 24}, {55, 33}, {60, 49}, {57, 70},
    {49, 91}, {36, 106}, {20, 108}, {7, 96}, {2, 75}, {3, 54}
};

/* One point per press in a 16-press cut cycle; the last point completes it. */
static const stone_point_t STONE_CUT[STONE_CUT_N] = {
    {45, 32}, {40, 36}, {43, 42}, {36, 46}, {38, 53}, {31, 57},
    {34, 64}, {27, 68}, {30, 75}, {22, 79}, {25, 86}, {18, 90},
    {21, 96}, {15, 99}, {18, 104}, {12, 106}
};

static const stone_point_t STONE_MINI[STONE_MINI_N] = {
    {4, 12}, {9, 10}, {12, 14}, {17, 11}, {21, 15}, {27, 12}, {31, 14}
};

static const stone_point_t STONE_FLECKS[STONE_FLECK_N] = {
    {12, 43}, {25, 31}, {35, 29}, {50, 40}, {53, 57}, {45, 65}, {51, 76},
    {39, 97}, {29, 101}, {12, 88}, {8, 67}, {20, 62}, {43, 53}, {32, 88}
};

/* Original 12x14 angular cutter, row-major MSB-first; no external sprite. */
static const uint8_t STONE_TOOL[28] = {
    0x03, 0xE0, 0x07, 0xF0,
    0x0C, 0x70, 0x18, 0x30,
    0x30, 0x10, 0x60, 0x10,
    0xC0, 0xF0, 0x7F, 0xC0,
    0x1F, 0x00, 0x0E, 0x00,
    0x0F, 0x00, 0x06, 0x00,
    0x06, 0x00, 0x0C, 0x00
};

static uint32_t stone_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static int stone_abs(int v) {
    return v < 0 ? -v : v;
}

static int heat_of(const kso_state_t *s) {
    uint32_t age;
    if (s->last_press_ms == 0u) return 0;
    age = s->now_ms - s->last_press_ms;
    if (age < 300u) return 4;
    if (age < 900u) return 3;
    if (age < 1800u) return 2;
    if (age < 3600u) return 1;
    return 0;
}

static int power_of(const kso_state_t *s) {
    return 1 + (int)s->wpm / 64;
}

static int cut_of(const kso_state_t *s) {
    return (int)((s->left_presses + s->right_presses) & 15u);
}

/* heat < 0 draws the dotted, uncut crack; heat 0 is a cold solid cut. */
static void stone_segment(kso_canvas_t *c, stone_point_t a, stone_point_t b,
                          int heat, int salt) {
    int x0 = a.x;
    int y0 = a.y;
    int dx = (int)b.x - x0;
    int dy = (int)b.y - y0;
    int ax = stone_abs(dx);
    int ay = stone_abs(dy);
    int steps = ax > ay ? ax : ay;

    if (steps == 0) {
        kso_px(c, x0, y0, true);
        return;
    }
    for (int step = 0; step <= steps; step++) {
        int x = x0 + dx * step / steps;
        int y = y0 + dy * step / steps;
        if (heat < 0) {
            if ((step + salt) % 3 != 0) kso_px(c, x, y, true);
            continue;
        }
        kso_px(c, x, y, true);
        if (heat == 1 && ((step + salt) & 3) == 0) kso_px(c, x + 1, y, true);
        if (heat >= 2 && ((step + salt) & 1) == 0) kso_px(c, x + 1, y, true);
        if (heat >= 3) kso_px(c, x, y + 1, true);
        if (heat >= 4 && ((step + salt) & 3) == 0) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y - 1, true);
        }
    }
}

static void stone_fissure(kso_canvas_t *c, const stone_point_t *path,
                          int count, int cut, int heat) {
    for (int i = 0; i < count - 1; i++) {
        stone_segment(c, path[i], path[i + 1], -1, i * 3);
    }
    for (int i = 0; i < cut && i < count - 1; i++) {
        int segment_heat = heat - (cut - 1 - i) / 4;
        if (segment_heat < 0) segment_heat = 0;
        stone_segment(c, path[i], path[i + 1], segment_heat, i * 3);
    }
}

static void stone_beam(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                       int power, int heat, uint32_t now_ms) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int steps = stone_abs(dx) > stone_abs(dy) ? stone_abs(dx) : stone_abs(dy);

    if (steps == 0) return;
    for (int step = 0; step <= steps; step++) {
        int x = x0 + dx * step / steps;
        int y = y0 + dy * step / steps;
        if (heat > 0 || (step & 3) == 0) kso_px(c, x, y, true);
        if (heat > 0 && power >= 2 && (step & 1) == 0) kso_px(c, x, y + 1, true);
        if (heat > 0 && power >= 3 && (step & 1) == 0) kso_px(c, x, y - 1, true);
        if (heat > 0 && power >= 4 && step % 3 == 0) kso_px(c, x + 1, y, true);
    }
    if (heat > 0) {
        /* The beam head travels on an ease_in_out curve, not linearly. */
        int t = ease_in_out((kso_sin32(now_ms / 100u) + 127) * 256 / 254);
        int hx = x0 + dx * t / 256;
        int hy = y0 + dy * t / 256;
        kso_fill_rect(c, hx - 1, hy - 1, 2, 2, true);
    }
}

static void stone_sparks(kso_canvas_t *c, int cx, int cy, int heat,
                         uint32_t now_ms, uint32_t age, uint32_t seed, int count) {
    uint32_t lift_ms;
    int lift;
    int level;
    if (heat <= 0) return;
    /* Eased lift: sparks decelerate as they rise (ease_out over 1400 ms). */
    lift_ms = age > 1400u ? 1400u : age;
    lift = ease_out(progress256(lift_ms, 1400u)) * 7 / 256;
    /* Bayer fade: spark density thins as the heat level decays. */
    level = heat * 4;
    for (int i = 0; i < count; i++) {
        uint32_t h = stone_hash(seed * 19u + (uint32_t)i * 11u);
        int range = heat + 1;
        int dx = (int)(h & 7u) - 4;
        int dy = (int)((h >> 3) & 7u) - 4;
        dx += kso_sin32(now_ms / 200u + (uint32_t)i * 5u) * range / 127;
        dy += kso_sin32(now_ms / 200u + (uint32_t)i * 3u + 8u) * range / 127;
        if (heat >= 2 || (h & 1u) == 0u) {
            int x = cx + dx;
            int y = cy + dy - lift;
            dither_px(c, x, y, level, true);
            if (heat >= 4 && (i & 1) == 0) {
                dither_px(c, x + 1, y, level, true);
                dither_px(c, x, y - 1, level, true);
            }
        }
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

static void draw_key(kso_canvas_t *c, int x, int y, const char *key) {
    char text[7];
    int i = 0;
    if (key[0] == '\0') {
        kso_draw_text(c, x, y, "-", true);
        return;
    }
    while (i < 6 && key[i] != '\0') {
        text[i] = key[i];
        i++;
    }
    text[i] = '\0';
    kso_draw_text(c, x, y, text, true);
}

static void rock_outline(kso_canvas_t *c) {
    for (int i = 0; i < STONE_ROCK_N; i++) {
        stone_point_t a = STONE_ROCK[i];
        stone_point_t b = STONE_ROCK[(i + 1) % STONE_ROCK_N];
        kso_line(c, a.x, a.y, b.x, b.y, true);
    }
    /* Sparse angular facets keep the slab basalt-like without filling it. */
    kso_line(c, 15, 28, 20, 38, true);
    kso_line(c, 20, 38, 12, 43, true);
    kso_line(c, 55, 33, 48, 43, true);
    kso_line(c, 48, 43, 53, 57, true);
    kso_line(c, 7, 96, 18, 90, true);
    kso_line(c, 49, 91, 39, 97, true);
    for (int i = 0; i < STONE_FLECK_N; i++) {
        uint32_t h = stone_hash((uint32_t)i * 23u + 5u);
        if ((h & 3u) != 0u) {
            kso_px(c, STONE_FLECKS[i].x, STONE_FLECKS[i].y, true);
            if ((h & 8u) != 0u) kso_px(c, STONE_FLECKS[i].x + 1, STONE_FLECKS[i].y, true);
        }
    }
}

static void focus_tabs(kso_canvas_t *c, uint8_t mods) {
    static const char LABELS[4] = {'C', 'S', 'A', 'G'};
    for (int i = 0; i < 4; i++) {
        int x = 1 + i * 16;
        bool active = (mods & (uint8_t)(1u << i)) != 0u;
        kso_rect(c, x, 11, 14, 10, true);
        if (active) kso_fill_rect(c, x + 1, 12, 12, 8, true);
        kso_draw_char(c, x + 5, 12, LABELS[i], !active);
    }
}

static void tile_outline(kso_canvas_t *c, int x, int y) {
    kso_line(c, x + 3, y, x + 28, y, true);
    kso_line(c, x + 28, y, x + 34, y + 5, true);
    kso_line(c, x + 34, y + 5, x + 32, y + 17, true);
    kso_line(c, x + 32, y + 17, x + 6, y + 18, true);
    kso_line(c, x + 6, y + 18, x, y + 12, true);
    kso_line(c, x, y + 12, x + 3, y, true);
}

static void test_tile(kso_canvas_t *c, int x, int y, const char *label,
                      int cut, int heat, uint32_t now_ms, uint32_t age,
                      uint32_t seed, int index) {
    int mini_cut = cut * (STONE_MINI_N - 1) / 15;
    int level = cut * 4 / 15;
    stone_point_t path[STONE_MINI_N];
    stone_point_t head;
    for (int i = 0; i < STONE_MINI_N; i++) {
        path[i].x = (int8_t)(STONE_MINI[i].x + x);
        path[i].y = (int8_t)(STONE_MINI[i].y + y);
    }
    tile_outline(c, x, y);
    kso_draw_text(c, x + 3, y + 2, label, true);

    /* Four small pips make the shared cut depth readable at a glance. */
    for (int i = 0; i < 4; i++) {
        int px = x + 27 + i * 2;
        kso_px(c, px, y + 3, true);
        kso_px(c, px, y + 7, true);
        if (i < level) kso_vline(c, px, y + 4, 3, true);
    }
    stone_fissure(c, path, STONE_MINI_N, mini_cut, heat);
    head = path[mini_cut];
    if (heat > 0) {
        /* Stagger: each coupon's sparks start 100 ms after the previous. */
        uint32_t tile_ms = now_ms >= (uint32_t)index * 100u ?
                           now_ms - (uint32_t)index * 100u : 0u;
        kso_fill_circle(c, head.x, head.y, heat >= 3 ? 1 : 0, true);
        stone_sparks(c, head.x, head.y, heat, tile_ms, age,
                     seed + (uint32_t)index * 31u, 2);
    }
}

static void emitter_schematic(kso_canvas_t *c, const kso_state_t *s, int power) {
    kso_round_rect(c, 50, 43, 11, 20, 2, true);
    kso_fill_rect(c, 53, 47, 5, 12, false);
    kso_hline(c, 53, 50, 5, true);
    kso_hline(c, 53, 54, 5, true);
    kso_hline(c, 53, 58, 5, true);
    kso_fill_circle(c, 47, 55, 3, true);
    kso_fill_circle(c, 47, 55, 1, false);

    /* Top and bottom connections make the cutter a small circuit diagram. */
    kso_line(c, 55, 43, 55, 36, true);
    kso_line(c, 55, 36, 61, 36, true);
    kso_rect(c, 58, 30, 5, 6, true);
    kso_line(c, 55, 62, 55, 77, true);
    kso_line(c, 55, 77, 61, 77, true);
    kso_rect(c, 58, 72, 5, 6, true);

    /* WPM selects one to four beam traces; one trace remains solid. */
    for (int i = 0; i < power; i++) {
        int yy = 55 + 2 * i - (power - 1);
        for (int x = 36; x < 45; x++) {
            if (i == power / 2 || ((x + i) & 1) == 0) kso_px(c, x, yy, true);
        }
    }
    /* Follow-through: the emitter glow lags the strike by one frame. */
    uint32_t lag_ms = s->now_ms >= 100u ? s->now_ms - 100u : 0u;
    int pulse = (kso_sin32(lag_ms / 100u) + 127) * 8 / 254;
    int glow = (kso_sin32(lag_ms / 200u + 8u) + 127) / 127;
    kso_vline(c, 36 + pulse, 54, 3, true);
    kso_px(c, 47 + 4 + glow, 55, true);
    kso_px(c, 47 - 4 - glow, 55, true);
    kso_px(c, 47, 55 + 4 + glow, true);
    kso_px(c, 47, 55 - 4 - glow, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int heat = heat_of(s);
    int cut = cut_of(s);
    int power = power_of(s);
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t seed = s->left_presses + s->right_presses;
    stone_point_t head = STONE_CUT[cut];
    const char *heat_name = heat == 0 ? "COLD" : (heat <= 2 ? "WARM" : "HOT");
    /* Anticipation: for one frame (100 ms) after a press the cutter recoils
     * 1 px and the beam holds as a dotted guide before the strike lands. */
    int strike = (s->last_press_ms != 0u && age < 100u) ? 0 : heat;
    int recoil = strike == 0 && heat > 0 ? 1 : 0;

    kso_draw_text_centered(c, 32, 1, "STONE", true);
    kso_draw_text(c, 2, 10, "BURNER", true);
    rock_outline(c);
    stone_beam(c, 49, 18, head.x, head.y, power, strike, s->now_ms);
    stone_fissure(c, STONE_CUT, STONE_CUT_N, cut, heat);
    kso_blit_mask(c, 49 - recoil, 12 - recoil, 12, 14, STONE_TOOL, true);

    if (strike > 0) {
        kso_fill_circle(c, head.x, head.y, strike >= 3 ? 2 : 1, true);
        if (strike >= 4) {
            kso_hline(c, head.x - 3, head.y, 7, true);
            kso_vline(c, head.x, head.y - 3, 7, true);
        }
    }
    stone_sparks(c, head.x, head.y, strike, s->now_ms, age, seed, 7);

    kso_draw_text(c, 2, 112, "CUT", true);
    draw_u32(c, 25, 112, (uint32_t)cut);
    kso_draw_text_centered(c, 49, 112, heat_name, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_u32(c, 25, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int heat = heat_of(s);
    int cut = cut_of(s);
    int power = power_of(s);
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t seed = s->left_presses + s->right_presses;
    const char *layer = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 1, "CUT LAB", true);
    focus_tabs(c, s->mods);
    test_tile(c, 1, 23, "NOW", cut, heat, s->now_ms, age, seed, 0);
    test_tile(c, 1, 45, "COOL", cut, heat / 2, s->now_ms, age, seed, 1);
    test_tile(c, 1, 67, "COLD", cut, 0, s->now_ms, age, seed, 2);
    emitter_schematic(c, s, power);

    kso_hline(c, 1, 91, 62, true);
    kso_draw_text(c, 2, 96, "WPM", true);
    draw_u32(c, 23, 96, s->wpm);
    for (int i = 0; i < 4; i++) {
        int x = 45 + i * 5;
        kso_rect(c, x, 96, 4, 7, true);
        if (i < power) kso_fill_rect(c, x + 1, 97, 2, 5, true);
    }
    kso_draw_text(c, 2, 108, "KEY", true);
    draw_key(c, 23, 108, s->last_key);
    kso_draw_marquee_centered(c, 1, 62, 119, layer, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
