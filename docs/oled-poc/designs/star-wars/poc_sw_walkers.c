// Animation: always
/*
 * PoC 54 — "Siege Walkers" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. The scene is stateless and deterministic
 * from now_ms and WPM; all motion uses integer math and kso_sin32 phases.
 * Original boxy geometry evokes heavy science-fiction siege walkers without
 * reproducing any copyrighted sprite, logo, or character design.
 *
 * Left:  a wide ice plain with two ridge lines and two original walkers.
 *        Each has a boxy body, neck, head, and four 2px legs in alternating
 *        sine phases; the body bobs by one pixel and hashed snow drifts past.
 * Right: a close-up of four stepping legs. The foreground ridge clears the
 *        lower legs to occlude them, while a 5px dart speeder crosses with an
 *        exhaust trail. SNOW FRONT and a WPM-derived wind readout stay fixed.
 *
 * Motion: ease-in-out on the dart speeder crossing (accelerates from the
 * left edge, decelerates off the right) with a perpendicular sine arc so the
 * flight path curves rather than sliding straight. Hero = walker gait
 * (alternating sine leg phases, 1px body bob — already organic). Support =
 * speeder crossing (eased arc, 100ms exhaust follow-through). Texture =
 * snowfall with Bayer-dithered depth fade (farther flakes render sparser).
 * All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define SW_RIDGE_SEGMENTS 8
#define SW_LEFT_SNOW 26
#define SW_RIGHT_SNOW 20
#define SW_SPEEDER_ARC 3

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

/* Position, scale, facing direction, and phase are the entire walker state. */
typedef struct {
    int x;
    int ground_y;
    int scale;
    int dir;
    uint32_t phase;
} walker_spec_t;

/* Ridge points are sampled every eight columns, including the right edge. */
static const int8_t SW_FAR_RIDGE[SW_RIDGE_SEGMENTS + 1] = {
    82, 78, 83, 79, 84, 80, 85, 81, 84
};
static const int8_t SW_NEAR_RIDGE[SW_RIDGE_SEGMENTS + 1] = {
    108, 104, 109, 105, 110, 106, 108, 105, 109
};
static const int8_t SW_CLOSE_RIDGE[SW_RIDGE_SEGMENTS + 1] = {
    88, 83, 87, 82, 86, 84, 89, 85, 88
};

/* Original 5x5 right-pointing dart, row-major and MSB-first. */
static const uint8_t SW_SPEEDER[5] = {
    0x40u, /* .#... */
    0x60u, /* .##.. */
    0x78u, /* .#### */
    0x60u, /* .##.. */
    0x40u  /* .#... */
};

/* Full-width deterministic hash; seeds stay fixed while now_ms advances them. */
static uint32_t sw_hash(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 97u;
    return n ^ (n >> 16);
}

static int sw_wind_level(const kso_state_t *s) {
    int level = (int)(s->wpm / 12u);
    if (level > 8) level = 8;
    return level;
}

/* Hashed seeds give each flake a stable lane; time supplies fall and drift.
 * Motion: texture layer — flakes higher in the span (farther away) render
 * sparser via Bayer dither, simulating atmospheric depth on the 1-bit panel. */
static void draw_snow(kso_canvas_t *c, const kso_state_t *s, uint32_t salt,
                      int top, int bottom, int count) {
    int span = bottom - top;
    if (span <= 0) return;

    int wind = sw_wind_level(s);
    uint32_t tick = s->now_ms / (100u - (uint32_t)wind * 6u);
    for (int i = 0; i < count; i++) {
        uint32_t h = sw_hash((uint32_t)i * 31u + salt);
        uint32_t h2 = sw_hash(h ^ ((uint32_t)i * 17u + 0x9e3779b9u));
        int fall = 1 + (int)((h >> 8) & 3u);
        int y = top + (int)((h2 + tick * (uint32_t)fall) % (uint32_t)span);
        uint32_t lane = h % 80u;
        uint32_t drift = tick * (1u + (uint32_t)wind / 3u);
        int x = (int)((lane + drift) % 80u) - 8;
        int sway = (kso_sin32(s->now_ms / 240u + (uint32_t)i * 3u) * 2) / 127;
        x += sway;
        /* Depth fade: flakes near the top of the span are dimmer (sparser). */
        int depth = (y - top) * 16 / (span > 0 ? span : 1);
        int opacity = 6 + depth * 10 / 16;  /* 6..16: far=sparse, near=solid */
        if (!dither_px(x, y, opacity)) continue;
        kso_px(c, x, y, true);
        if ((h & 7u) == 0u && dither_px(x + 1, y, opacity)) kso_px(c, x + 1, y, true);
    }
}

static int ridge_at(const int8_t *points, int x) {
    if (x < 0) x = 0;
    if (x >= (int)KSO_WIDTH) x = (int)KSO_WIDTH - 1;
    int segment = x / 8;
    int offset = x - segment * 8;
    int y0 = points[segment];
    int y1 = points[segment + 1];
    return y0 + (y1 - y0) * offset / 8;
}

/* When occlude is true, clear everything below the ridge before inking it. */
static void draw_ridge(kso_canvas_t *c, const int8_t *points, bool occlude) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = ridge_at(points, x);
        if (occlude) kso_vline(c, x, y, (int)KSO_HEIGHT - y, false);
        kso_px(c, x, y, true);
    }
}

/* Sparse grains and moving wind streaks keep the foreground from going flat. */
static void draw_ground_texture(kso_canvas_t *c, const int8_t *points,
                                const kso_state_t *s, int bottom) {
    for (int x = 0; x < (int)KSO_WIDTH; x += 3) {
        int top = ridge_at(points, x) + 3;
        for (int y = top; y < bottom; y += 5) {
            uint32_t h = sw_hash((uint32_t)x * 19u + (uint32_t)y * 23u);
            if ((h & 3u) == 0u) {
                kso_px(c, x + (int)((h >> 8) & 1u), y, true);
            }
        }
    }

    int wind = sw_wind_level(s);
    uint32_t drift = s->now_ms / (90u - (uint32_t)wind * 5u);
    for (int i = 0; i < 7; i++) {
        uint32_t h = sw_hash((uint32_t)i * 47u + 903u);
        uint32_t travel = drift * (1u + (uint32_t)(i & 1));
        int x = (int)((h + travel) % 78u) - 7;
        int y = ridge_at(points, x) + 4 + (int)((h >> 8) % 10u);
        if (y < bottom) {
            int len = 2 + (int)(h & 3u);
            kso_hline(c, x, y, len, true);
        }
    }
}

/* Two parallel Bresenham segments make every leg exactly two pixels wide. */
static void draw_leg(kso_canvas_t *c, int hip_x, int hip_y, int ground_y,
                     uint32_t phase, int stride, int lift_max) {
    int swing = (kso_sin32(phase) * stride) / 127;
    int lift = ((kso_sin32(phase + 8u) + 127) * lift_max) / 254;
    int foot_x = hip_x + swing;
    int foot_y = ground_y - lift;
    int knee_x = hip_x + swing / 2;
    int knee_y = hip_y + (foot_y - hip_y) / 2;

    kso_line(c, hip_x, hip_y, knee_x, knee_y, true);
    kso_line(c, hip_x + 1, hip_y, knee_x + 1, knee_y, true);
    kso_line(c, knee_x, knee_y, foot_x, foot_y, true);
    kso_line(c, knee_x + 1, knee_y, foot_x + 1, foot_y, true);
    kso_hline(c, foot_x - 1, foot_y, 4, true);
}

/* Original geometric walker: four legs, armored box, angled neck, and head. */
static void draw_walker(kso_canvas_t *c, const walker_spec_t *spec,
                        uint32_t now_ms) {
    int u = spec->scale;
    int body_w = 12 * u;
    int body_h = 5 * u;
    int leg_len = 15 * u;
    int bob = (kso_sin32(now_ms / 170u + spec->phase) + 127) / 254;
    int body_y = spec->ground_y - leg_len - body_h - bob;
    uint32_t gait = now_ms / 125u + spec->phase;

    /* Diagonal pairs are half a cycle apart; the body hides their hip joints. */
    for (int i = 0; i < 4; i++) {
        int hip_x = spec->x + (2 + i * 3) * u;
        uint32_t phase = gait + ((i == 1 || i == 2) ? 16u : 0u);
        draw_leg(c, hip_x, body_y + body_h - 1, spec->ground_y,
                 phase, 2 * u + 1, u + 2);
    }

    int head_w = 7 * u;
    int head_h = 4 * u;
    int head_x = spec->dir > 0
        ? spec->x + body_w + 2 * u
        : spec->x - head_w - 2 * u;
    int head_y = body_y - 10 * u;
    int neck_base_x = spec->dir > 0
        ? spec->x + body_w - 2 * u
        : spec->x + 2 * u;
    int neck_top_x = spec->dir > 0
        ? head_x + 2 * u
        : head_x + head_w - 1 - 2 * u;
    int neck_base_y = body_y + 2 * u;
    int neck_top_y = head_y + head_h - 1;
    for (int t = 0; t < u; t++) {
        kso_line(c, neck_base_x + t, neck_base_y,
                 neck_top_x + t, neck_top_y, true);
    }

    kso_fill_round_rect(c, spec->x, body_y, body_w, body_h, u, true);
    kso_fill_rect(c, spec->x + 2 * u, body_y - u, body_w - 4 * u, u, true);
    kso_hline(c, spec->x + 2 * u, body_y + 2 * u, body_w - 4 * u, false);
    kso_vline(c, spec->x + 6 * u, body_y + u, body_h - 2 * u, false);

    kso_fill_rect(c, head_x, head_y, head_w, head_h, true);
    int snout_w = 3 * u;
    int snout_x = spec->dir > 0
        ? head_x + head_w - 1
        : head_x - snout_w + 1;
    kso_fill_rect(c, snout_x, head_y + 2 * u, snout_w, 2 * u, true);
    int eye_x = spec->dir > 0
        ? head_x + head_w - 3 * u
        : head_x + 2 * u;
    kso_fill_rect(c, eye_x, head_y + u, u, u, false);
}

/* Cropped close-up: the ridge pass later removes the lower leg segments. */
static void draw_close_walker(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t gait = s->now_ms / 125u + 3u;
    int bob = (kso_sin32(gait) + 127) / 254;
    int body_y = 25 - bob;

    for (int i = 0; i < 4; i++) {
        int hip_x = 5 + i * 16;
        uint32_t phase = gait + ((i == 1 || i == 2) ? 16u : 0u);
        draw_leg(c, hip_x, body_y + 14, 96, phase, 8, 12);
    }

    kso_fill_rect(c, -8, body_y, 80, 15, true);
    kso_hline(c, -8, body_y + 4, 80, false);
    kso_hline(c, -8, body_y + 10, 80, false);
    kso_fill_rect(c, -8, body_y + 13, 80, 2, true);
}

/* A fast original dart with a broken exhaust trail, scaled by typing wind.
 * Motion: ease-in-out across the screen (accelerates in, decelerates out)
 * with a perpendicular sine arc (SW_SPEEDER_ARC px) so the path curves.
 * Exhaust trail follows through 100ms behind the dart. */
static void draw_speeder(kso_canvas_t *c, const kso_state_t *s) {
    int wind = sw_wind_level(s);
    uint32_t cycle = 2600u - (uint32_t)wind * 120u;
    uint32_t t = (s->now_ms + 400u) % cycle;
    int progress = (int)(t * 256u / cycle);
    int eased = ease_in_out(progress);
    int x = -8 + (eased * 80) / 256;
    /* Arc: perpendicular sine offset peaks mid-crossing, zero at edges. */
    int arc = (kso_sin32((uint32_t)(progress * 16 / 256)) * SW_SPEEDER_ARC) / 127;
    int y = 17 + arc + (kso_sin32(s->now_ms / 160u) * 2) / 127;
    uint32_t flicker = s->now_ms / 70u;

    for (int i = 0; i < 6; i++) {
        if (i < 2 || ((flicker + (uint32_t)i) & 1u) == 0u) {
            kso_px(c, x - 2 - i * 2, y + 2 + (i & 1), true);
        }
    }
    kso_blit_mask(c, x, y, 5, 5, SW_SPEEDER, true);
}

static void draw_wind_status(kso_canvas_t *c, uint8_t wpm) {
    unsigned speed = 8u + (unsigned)wpm / 3u;
    char text[8] = {
        'W', 'I', 'N', 'D', ' ',
        (char)('0' + (speed / 10u) % 10u),
        (char)('0' + speed % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 119, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const walker_spec_t far = {39, 88, 1, 1, 7u};
    const walker_spec_t near = {1, 111, 2, 1, 0u};

    draw_snow(c, s, 11u, 12, 116, SW_LEFT_SNOW);
    draw_ridge(c, SW_FAR_RIDGE, false);
    draw_walker(c, &far, s->now_ms);
    draw_ridge(c, SW_FAR_RIDGE, false);

    /* The near ridge is a real occluder, not just a line over the scene. */
    draw_ridge(c, SW_NEAR_RIDGE, true);
    draw_ground_texture(c, SW_NEAR_RIDGE, s, 116);
    draw_walker(c, &near, s->now_ms);
    draw_ridge(c, SW_NEAR_RIDGE, false);
    draw_snow(c, s, 91u, 112, 117, 8);

    kso_draw_text_centered(c, 32, 2, "ICE WORLD", true);
    kso_draw_text_centered(c, 32, 119, "WALKERS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_snow(c, s, 101u, 12, 104, SW_RIGHT_SNOW);
    draw_close_walker(c, s);

    /* Clear below the foreground ridge so the stepping legs are occluded. */
    draw_ridge(c, SW_CLOSE_RIDGE, true);
    draw_ground_texture(c, SW_CLOSE_RIDGE, s, 104);
    draw_ridge(c, SW_CLOSE_RIDGE, false);
    draw_speeder(c, s);
    draw_snow(c, s, 171u, 92, 104, 8);

    kso_draw_text_centered(c, 32, 109, "SNOW FRONT", true);
    draw_wind_status(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
