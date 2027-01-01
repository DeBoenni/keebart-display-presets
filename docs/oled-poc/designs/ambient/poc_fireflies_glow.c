// Animation: balanced
/*
 * PoC 301 — "Glow Swarm" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a dusk meadow on the left half, a still lake on the right.
 * Every firefly owns a hashed seed that fixes its Lissajous amplitude, phase
 * and blink, so one state snapshot plus one clock value always paint one
 * frame. Typing shortens every path period and grows the left swarm; the star
 * field, the meadow crest and the lake haze hold an idle frame above the blank
 * floor that a swarm alone would sink below.
 *
 * Left:  up to fourteen fireflies over twinkling stars and a rolling crest.
 * Right: horizon line at y=96, ten fireflies, hashed haze, last-key chip.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: all drift is sinusoidal (naturally eased); the phase beat is
 *     quantized to 100ms frames scaled by typing speed (3..6 steps/frame).
 *   Layers: HERO = the swarm wake-up as typing grows the count; SUPPORT =
 *     the last-key chip; TEXTURE = stars, meadow crest and lake haze.
 *   Fades: firefly glow and star twinkle are now Bayer-dithered density
 *     fades driven by their blink sines (soft pulses, not binary arms);
 *     fireflies past the idle minimum fade in at reduced dither density
 *     instead of popping into existence (density stagger).
 *   Timing: beat quantized to 100ms; all sine divisors unchanged in phase
 *     units; no sub-100ms time constants remain.
 */
#include "oled_canvas.h"

#define SWARM_MIN 8
#define SWARM_MAX 14
#define SWARM_FAR 10
#define STAR_COUNT 30

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* One avalanche mix per firefly or star: a stable seed out of a plain index. */
static uint32_t hash32(uint32_t v) {
    v ^= v >> 16;
    v *= 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return v;
}

static int clamp_px(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* now_ms counted in 100ms frames, scaled by typing speed: 3 phase steps per
 * frame at rest up to 6 at 120 wpm, so faster typing stirs every path at
 * once. Quantized: no sub-100ms time constant. */
static uint32_t beat(const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    return (s->now_ms / 100u) * (3u + fast / 40u);
}

/* One firefly: a lit core plus a Bayer-dithered glow that follows the blink
 * sine as a density fade (soft pulse, not binary arms). `vis` (0..16) caps
 * the glow for fireflies still fading into the swarm. */
static void firefly(kso_canvas_t *c, int x, int y, uint32_t t, uint32_t seed, int vis) {
    int blink = kso_sin32(t + seed * 11u);
    int level = (blink + 127) * 8 / 127;          /* 0..16 */
    if (level > vis) level = vis;
    int core = level < 4 ? 4 : level;             /* core never fully off */
    if (bayer_on(x, y, core)) kso_px(c, x, y, true);
    if (level >= 8) {
        if (bayer_on(x - 1, y, level)) kso_px(c, x - 1, y, true);
        if (bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
        if (bayer_on(x, y - 1, level)) kso_px(c, x, y - 1, true);
        if (bayer_on(x, y + 1, level)) kso_px(c, x, y + 1, true);
    } else if (level <= 2) {
        if (bayer_on(x + 1, y + 1, level)) kso_px(c, x + 1, y + 1, true);
    }
}

/* Hashed Lissajous drift: two sine terms at independent rates around a hashed
   base point, clamped inside the band the caller reserved for the swarm.
   Fireflies past the idle minimum fade in at reduced dither density. */
static void swarm(kso_canvas_t *c, const kso_state_t *s, int count, int y_top, int y_bot) {
    uint32_t t = beat(s);
    int span = y_bot - y_top + 1;
    if (span < 1) span = 1;
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 0x9e37u);
        int bx = 5 + (int)(h % 54u);
        int by = y_top + (int)((h >> 6) % (uint32_t)span);
        int ax = 4 + (int)((h >> 12) % 12u);
        int ay = 3 + (int)((h >> 17) % 9u);
        int x = bx + kso_sin32(t / 4u + (h >> 21)) * ax / 127;
        int y = by + kso_sin32(t / 7u + (h >> 26)) * ay / 127;
        int vis = 16;
        if (i >= SWARM_MIN) {
            vis = 4 + (count - i) * 4;             /* newest faintest */
            if (vis > 16) vis = 16;
            if (vis < 0) vis = 0;
        }
        firefly(c, clamp_px(x, 2, 61), clamp_px(y, y_top - 3, y_bot + 3), t, h, vis);
    }
}

/* Twinkling sky: fixed hashed places, Bayer-dithered twinkle driven by the
   slow sine (density fade); the bright phase grows a second dithered dot. */
static void star_field(kso_canvas_t *c, uint32_t t, int y_top, int y_bot) {
    int span = y_bot - y_top + 1;
    if (span < 1) span = 1;
    for (int i = 0; i < STAR_COUNT; i++) {
        uint32_t h = hash32((uint32_t)i * 977u + 31u);
        int x = 2 + (int)(h % 60u);
        int y = y_top + (int)((h >> 7) % (uint32_t)span);
        int tw = kso_sin32(t / 3u + (uint32_t)i * 5u);
        int level = (tw + 127) * 8 / 127;           /* 0..16 */
        if (bayer_on(x, y, level < 3 ? 3 : level)) kso_px(c, x, y, true);
        if (level >= 13 && bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
    }
}

/* Rolling meadow: two crest lines plus upright ticks that slide with the wind,
   so the lower third of the panel is never empty. */
static void meadow(kso_canvas_t *c, uint32_t t) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int near_y = 100 + kso_sin32(t / 6u + (uint32_t)x / 2u) * 6 / 127;
        int far_y = 118 + kso_sin32(t / 9u + (uint32_t)(x + 24) / 2u) * 5 / 127;
        kso_px(c, x, near_y, true);
        kso_px(c, x, far_y, true);
        if (((x + (int)(t / 8u)) & 3) == 0) kso_vline(c, x, far_y - 3, 3, true);
    }
}

/* Lake surface: hashed dotted rows under the horizon whose gaps slide, so the
   near field reads as water without a single filled band. */
static void lake_haze(kso_canvas_t *c, uint32_t t) {
    for (int row = 0; row < 7; row++) {
        int y = 99 + row * 4;
        uint32_t slide = t / (5u + (uint32_t)row) + (uint32_t)row * 13u;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            uint32_t h = hash32((uint32_t)x * 31u + slide * 7u + (uint32_t)row * 4099u);
            if (h % 5u < 2u) kso_px(c, x, y, true);
        }
    }
}

/* Last-key chip: the key name when there is one, the layer name otherwise, and
   a marquee for names wider than the chip. */
static void key_chip(kso_canvas_t *c, const kso_state_t *s) {
    const char *label = s->last_key[0] ? s->last_key : s->layer_name;
    if (!label[0]) label = "BASE";
    kso_round_rect(c, 2, 3, 60, 12, 4, true);
    kso_draw_marquee_centered(c, 4, 56, 6, label, s->now_ms, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = beat(s);
    int count = SWARM_MIN + (int)s->wpm / 12;
    if (count > SWARM_MAX) count = SWARM_MAX;
    star_field(c, t, 8, 92);
    meadow(c, t);
    swarm(c, s, count, 26, 88);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = beat(s);
    kso_hline(c, 0, 96, (int)KSO_WIDTH, true);
    lake_haze(c, t);
    swarm(c, s, SWARM_FAR, 24, 88);
    key_chip(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
