// Animation: always
/*
 * PoC 54 — "Podracer" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. An original geometric desert-racer homage;
 * every frame is stateless and deterministic from now_ms and the state snapshot.
 * WPM scales turbine rotation, cockpit bounce, exhaust and track speed.
 *
 * Left:  side view with two r=7 turbine engines on cable outriggers, a bobbing
 *        cockpit, scrolling desert track, and four staggered dotted dust puffs.
 * Right: cockpit POV with huge vibrating edge nacelles, perspective track dashes
 *        rushing toward the horizon, and a lap counter driven by total presses.
 *
 * Motion: ease-out on dust puff expansion (bursts fast, settles slow) with
 * Bayer-dithered fade-out over the last 400ms of each puff's life. Hero =
 * cockpit + turbine assembly (sine bounce, continuous). Support = dust puffs
 * (staggered 400ms apart, eased arcs). Texture = desert track scroll
 * (linear — correct for continuous ground motion). All durations 100ms-quantized.
 */
#include "oled_canvas.h"

#define PR_DUST_CYCLE_MS 1600u
#define PR_TRACK_CYCLE   256u
#define PR_DUST_FADE_MS  400u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Bayer-dithered pixel: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Original 12x8 cockpit mask, row-major MSB-first 1bpp (two bytes per row). */
static const uint8_t PR_COCKPIT[16] = {
    0x0F, 0x00,   /* ....####.... */
    0x3F, 0xC0,   /* ..########.. */
    0x7F, 0xE0,   /* .##########. */
    0x70, 0xE0,   /* .###....###. */
    0x70, 0xE0,   /* .###....###. */
    0xFF, 0xF0,   /* ############ */
    0x3F, 0xC0,   /* ..########.. */
    0x19, 0x80    /* ...##..##... */
};

/* A positive baseline keeps the scene alive at zero WPM; typing adds speed. */
static uint32_t pr_speed(const kso_state_t *s) {
    return 1u + (uint32_t)s->wpm / 16u;
}

/* Separate time bases keep the track fast without making the turbines alias. */
static uint32_t pr_travel(const kso_state_t *s) {
    return (s->now_ms / 32u) * pr_speed(s);
}

static uint32_t pr_motion(const kso_state_t *s) {
    return (s->now_ms / 100u) * pr_speed(s);
}

static void pr_draw_wpm(kso_canvas_t *c, int y, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + wpm / 100u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, y, text, true);
}

/* One lap per combined press, wrapping after LAP 99. */
static void pr_draw_lap(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t lap = 1u + total % 99u;
    char text[7] = {
        'L', 'A', 'P', ' ',
        (char)('0' + (lap / 10u) % 10u),
        (char)('0' + lap % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 113, text, true);
}

/* Ring, hollow core, four rotating spokes and a hub; all geometry is integer. */
static void pr_turbine(kso_canvas_t *c, int cx, int cy, int r, int inner,
                       uint32_t phase) {
    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_circle(c, cx, cy, inner, false);
    for (uint32_t i = 0u; i < 4u; i++) {
        uint32_t angle = phase + i * 8u;
        int dx = kso_sin32(angle) * inner / 127;
        int dy = kso_sin32(angle + 8u) * inner / 127;
        kso_line(c, cx, cy, cx + dx, cy + dy, true);
    }
    kso_fill_circle(c, cx, cy, r > 7 ? 2 : 1, true);
}

static void pr_desert(kso_canvas_t *c) {
    /* A small ring sun and two sine-contoured dune lines. */
    kso_fill_circle(c, 51, 20, 6, true);
    kso_fill_circle(c, 51, 20, 5, false);
    kso_vline(c, 51, 10, 2, true);
    kso_hline(c, 41, 20, 3, true);
    kso_hline(c, 58, 20, 3, true);

    for (int x = 0; x < 64; x++) {
        int near_y = 36 + kso_sin32((uint32_t)x / 4u) * 3 / 127;
        int far_y = 43 + kso_sin32((uint32_t)x / 5u + 9u) * 2 / 127;
        kso_px(c, x, near_y, true);
        if ((x & 1) == 0) kso_px(c, x, far_y, true);
    }
}

static void pr_ground(kso_canvas_t *c, uint32_t travel) {
    int scroll = (int)(travel & 15u);
    kso_hline(c, 0, 100, 64, true);
    for (int x = -16; x < 80; x += 16) {
        kso_hline(c, x - scroll, 105, 9, true);
    }
}

/* Eight sine-placed dots make an expanding ring without a filled-circle outline.
 * Motion: radius eases out (fast burst, gentle settle); the last 400ms of life
 * fades via Bayer dither instead of a binary pop-off. */
static void pr_dust_puff(kso_canvas_t *c, int cx, int cy, int r,
                         uint32_t seed, uint32_t age) {
    /* Bayer fade-opacities over the final PR_DUST_FADE_MS of life. */
    int opacity = 16;
    if (age > PR_DUST_CYCLE_MS - PR_DUST_FADE_MS) {
        opacity = 16 - (int)((age - (PR_DUST_CYCLE_MS - PR_DUST_FADE_MS)) * 16u
                             / PR_DUST_FADE_MS);
    }
    for (uint32_t i = 0u; i < 8u; i++) {
        uint32_t angle = i * 4u + ((seed >> 24) & 3u);
        int dx = kso_sin32(angle) * r / 127;
        int dy = kso_sin32(angle + 8u) * r / 127;
        if (age > 1200u && ((i + age / 120u + (seed >> 8)) & 1u) != 0u) {
            continue;
        }
        int px = cx + dx;
        int py = cy + dy;
        if (dither_px(px, py, opacity)) kso_px(c, px, py, true);
    }
}

/* Four puffs share a fixed 1.6 s life; one is born every 400 ms (stagger).
 * Radius and drift ease out so each puff bursts then hangs before fading. */
static void pr_dust(kso_canvas_t *c, uint32_t now_ms, uint32_t speed) {
    for (uint32_t i = 0u; i < 4u; i++) {
        uint32_t local = now_ms + i * (PR_DUST_CYCLE_MS / 4u);
        uint32_t age = local % PR_DUST_CYCLE_MS;
        uint32_t birth = local / PR_DUST_CYCLE_MS;
        uint32_t h = (birth * 4u + i) * 2654435761u + 97u;
        int p = (int)(age * 256u / PR_DUST_CYCLE_MS);
        int eased = ease_out(p);
        int r = 1 + (eased * 5) / 256;
        int drift = (eased * (int)(10u + speed * 2u)) / 256;
        int x = 26 - drift + (int)((h >> 24) % 3u) - 1;
        int y = 97 - (eased * 10) / 256;
        pr_dust_puff(c, x, y, r, h, age);
    }
}

static void pr_cockpit(kso_canvas_t *c, int cx, int cy) {
    kso_blit_mask(c, cx - 6, cy - 4, 12, 8, PR_COCKPIT, true);
    kso_fill_rect(c, cx - 2, cy - 1, 4, 2, false);
    kso_line(c, cx, cy - 4, cx + 2, cy - 9, true);
    kso_px(c, cx + 2, cy - 9, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t speed = pr_speed(s);
    uint32_t motion = pr_motion(s);
    int bounce = kso_sin32(motion) * 2 / 127;
    int vibration = ((s->now_ms / 100u) & 1u) == 0u ? -1 : 1;
    int left_y = 54 + bounce + vibration;
    int right_y = 54 + bounce - vibration;
    int cockpit_y = 76 + kso_sin32(motion + 5u) * 3 / 127;

    pr_desert(c);
    pr_ground(c, pr_travel(s));
    pr_dust(c, s->now_ms, speed);

    /* Twin exhausts lengthen with speed and sit behind the cockpit mask. */
    for (uint32_t i = 0u; i < 2u; i++) {
        int x = 30 + (int)i * 4;
        int len = 2 + (int)(speed & 3u);
        kso_vline(c, x, cockpit_y + 4, len, true);
        if (((motion + i) & 1u) != 0u) kso_px(c, x, cockpit_y + 4 + len, true);
    }

    /* Sagging cable outriggers join both engines to the central cockpit. */
    kso_line(c, 14, left_y + 6, 23, 68 + bounce, true);
    kso_line(c, 23, 68 + bounce, 28, cockpit_y - 2, true);
    kso_line(c, 50, right_y + 6, 41, 68 + bounce, true);
    kso_line(c, 41, 68 + bounce, 36, cockpit_y - 2, true);

    pr_turbine(c, 14, left_y, 7, 5, motion);
    pr_turbine(c, 50, right_y, 7, 5, motion + 8u);
    pr_cockpit(c, 32, cockpit_y);

    kso_fill_rect(c, 0, 0, 64, 11, false);
    kso_draw_text_centered(c, 32, 2, "PODRACER", true);
    kso_hline(c, 0, 112, 64, true);
    pr_draw_wpm(c, 118, s->wpm);
}

/* Q8.8 depth makes each dash shrink as it rushes up toward the horizon. */
static void pr_track(kso_canvas_t *c, uint32_t travel) {
    kso_line(c, 18, 110, 31, 32, true);
    kso_line(c, 46, 110, 32, 32, true);
    kso_hline(c, 24, 32, 16, true);

    for (uint32_t i = 0u; i < 6u; i++) {
        uint32_t phase = (travel + i * 43u) & (PR_TRACK_CYCLE - 1u);
        uint32_t depth = PR_TRACK_CYCLE - phase;
        uint32_t square = depth * depth;
        int y = 32 + (int)((square * 72u) >> 16);
        int len = 1 + (int)(square >> 14);
        int half_w = 1 + (int)(depth >> 7);
        kso_fill_rect(c, 32 - half_w, y, 2 * half_w + 1, len, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t motion = pr_motion(s);
    int vibration = ((s->now_ms / 100u) & 1u) == 0u ? -1 : 1;

    pr_track(c, pr_travel(s));

    /* Off-screen centers leave only the huge inner nacelle arcs in view. */
    pr_turbine(c, -3, 54 + vibration, 18, 14, motion);
    pr_turbine(c, 66, 54 - vibration, 18, 14, motion + 8u);

    /* Fixed cockpit rim frames the moving track. */
    kso_line(c, 0, 91, 13, 110, true);
    kso_line(c, 63, 91, 50, 110, true);
    kso_hline(c, 13, 110, 38, true);

    kso_fill_rect(c, 0, 0, 64, 11, false);
    kso_draw_text_centered(c, 32, 2, "POD POV", true);
    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    pr_draw_lap(c, s);
    pr_draw_wpm(c, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
