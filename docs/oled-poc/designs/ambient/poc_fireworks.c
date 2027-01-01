// Animation: always
/*
 * PoC 4 — "Sylvester Fireworks" (OLED 64x128, Sofle Choc Pro).
 *
 * New Year fireworks, fully driven by now_ms (stateless, deterministic).
 * Left:  twinkling starfield + two rockets that launch, rise and burst.
 * Right: one big centered burst + scrolling "HAPPY NEW YEAR" marquee.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all durations are multiples of
 *   100 ms.
 *   HERO    — each rocket/burst cycle: 100 ms anticipation (the rocket
 *             crouches on the pad, 1 px shorter), a 900 ms ease-out rise
 *             (fast off the pad, decelerating into the apex), then the burst:
 *             sparks expand on an ease-out curve with gravity (parabolic
 *             arcs) while the flash core fades out over 300 ms through Bayer
 *             dither — the sparks outlive the core by over a second
 *             (follow-through).
 *   SUPPORT — rocket trail pixels fade with distance via Bayer dither;
 *             burst sparks dim in 5 staggered groups 100 ms apart (cap 500 ms).
 *   TEXTURE — starfield twinkles through Bayer dither density (was binary
 *             on/off), periods quantized to 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define FW_CYCLE_MS 4200u
#define FW_RISE_MS 900u
#define FW_BURST_MS 1600u

/* Particle burst: 14 sparks radiating from (cx,cy) on eased, decelerating
 * arcs, falling with gravity. Sparks fade via Bayer dither in 5 staggered
 * groups; the flash core fades over 300 ms and the sparks outlive it. */
static void fw_burst(kso_canvas_t *c, int cx, int cy, uint32_t age, uint32_t seed) {
    if (age >= FW_BURST_MS) return;
    for (int i = 0; i < 14; i++) {
        uint32_t ph = (uint32_t)i * 2u + (seed & 7u);   /* direction 0..31 */
        int dx = kso_sin32(ph);
        int dy = kso_sin32(ph + 8u);                    /* cos via phase shift */
        uint32_t speed = 34u + (seed % 3u) * 10u;
        /* ease-out expansion: sparks decelerate as they fly outward */
        int dist = (int)((uint32_t)ease_out((int)(age * 256u / FW_BURST_MS)) * speed / 256u);
        int x = cx + dx * dist / 127;
        int y = cy + dy * dist / 127 + (int)(age * age / 120000u);
        /* staggered fade: 5 groups start dimming 100 ms apart (cap 500 ms) */
        uint32_t fade_start = 800u + (uint32_t)(i % 5) * 100u;
        int level = 16;
        if (age > fade_start) {
            level = 16 - (int)((age - fade_start) * 16u / (FW_BURST_MS - fade_start));
        }
        /* gentle twinkle on top of the fade */
        level -= (kso_sin32(age / 100u + (uint32_t)i * 3u) + 127) / 48;
        if (level < 0) level = 0;
        px_dither(c, x, y, level);
        px_dither(c, x + 1, y, level);
        px_dither(c, x, y + 1, level);
        px_dither(c, x + 1, y + 1, level);
    }
    /* flash core: dithered fade over 300 ms (sparks outlive it: follow-through) */
    if (age < 300u) {
        int level = 16 - (int)(age * 16u / 300u);
        for (int dy = -3; dy <= 3; dy++) {
            for (int dx = -3; dx <= 3; dx++) {
                if (dx * dx + dy * dy <= 9) px_dither(c, cx + dx, cy + dy, level);
            }
        }
    }
}

/* One rocket cycle: 100 ms anticipation crouch, ease-out rise during
 * FW_RISE_MS, then burst at the apex. */
static void fw_rocket(kso_canvas_t *c, uint32_t now_ms, uint32_t offset,
                      int x, int apex_y, uint32_t seed) {
    uint32_t ph = (now_ms + offset) % FW_CYCLE_MS;
    if (ph >= FW_CYCLE_MS - 100u) {
        /* anticipation: rocket crouches on the pad, 1 px shorter, 1 frame */
        kso_px(c, x, 119, true);
        kso_px(c, x, 120, true);
        return;
    }
    if (ph < FW_RISE_MS) {
        /* rise with ease-out: fast off the pad, decelerating into the apex */
        int t = ease_out((int)(ph * 256u / FW_RISE_MS));
        int head_y = 120 - (t * (120 - apex_y)) / 256;
        kso_px(c, x, head_y, true);
        kso_px(c, x - 1, head_y + 1, true);
        kso_px(c, x + 1, head_y + 1, true);
        /* trail: Bayer-dithered fade with distance behind the head */
        for (int y = head_y + 2; y <= 120; y++) {
            int level = 16 - (y - head_y);
            if (level > 0) px_dither(c, x, y, level);
        }
    } else if (ph < FW_RISE_MS + FW_BURST_MS) {
        fw_burst(c, x, apex_y, ph - FW_RISE_MS, seed);
    }
}

static void starfield(kso_canvas_t *c, uint32_t now_ms) {
    static const uint8_t STARS[10][3] = {
        {5, 8, 23}, {17, 14, 31}, {30, 6, 19}, {44, 11, 29},
        {57, 18, 23}, {10, 30, 37}, {26, 26, 21}, {50, 34, 31},
        {37, 40, 17}, {60, 48, 27},
    };
    for (unsigned i = 0; i < 10u; i++) {
        uint32_t period = (uint32_t)STARS[i][2] * 100u;  /* quantized to 100 ms */
        uint32_t phase = ((now_ms + i * 300u) % period) * 16u / period;
        /* Bayer twinkle: dither density follows a triangle instead of binary */
        int level = phase < 8u ? (int)phase * 2 : (16 - (int)phase) * 2;
        px_dither(c, STARS[i][0], STARS[i][1], level);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    starfield(c, s->now_ms);
    /* two rockets on deliberately staggered cycles (half a cycle apart) */
    fw_rocket(c, s->now_ms, 0u, 14, 30, 5u);
    fw_rocket(c, s->now_ms, FW_CYCLE_MS / 2u, 46, 42, 19u);
    /* ground line */
    kso_hline(c, 0, 121, 64, true);
    kso_draw_text_centered(c, 32, 2, "HNY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    starfield(c, s->now_ms + 900u);
    /* one big central burst on a 3 s cycle */
    uint32_t ph = s->now_ms % 3000u;
    if (ph >= 2900u) {
        /* anticipation: shell crouches at the pad for 1 frame */
        kso_px(c, 32, 107, true);
        kso_px(c, 32, 108, true);
    } else if (ph < 400u) {
        /* rising shell, ease-out into the burst point */
        int t = ease_out((int)(ph * 256u / 400u));
        int y = 108 - (t * 60) / 256;
        kso_px(c, 32, y, true);
        kso_px(c, 32, y + 1, true);
    } else if (ph < 400u + FW_BURST_MS) {
        fw_burst(c, 32, 48, ph - 400u, (s->now_ms / 3000u) * 7u + 3u);
    }
    kso_hline(c, 0, 100, 64, true);
    kso_draw_marquee_centered(c, 2, 60, 106, "HAPPY NEW YEAR * 2027", s->now_ms, true);
    kso_draw_marquee_centered(c, 2, 60, 118, "HAPPY NEW YEAR * 2027", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
