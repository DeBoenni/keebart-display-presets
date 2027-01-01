// Animation: balanced
/*
 * PoC 55 — "Force Lightning" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps active, 2 fps after 10 s idle, sleep after 60 s.
 * Every pixel is derived from now_ms and the state snapshot; no persistent
 * mutable state, heap, floating point, or device access is used. Hashes rebuild
 * the bolts every 70 ms, while sine phases provide gentle hand/hood motion.
 * WPM and a recent press increase the storm's jitter, glow, and impact flare.
 *
 * Left:  an original open-palm silhouette at bottom center emits three jagged
 *        eight-segment bolts. Two fork branches and sparse isolated glow dots
 *        accompany them; the palm and its charge motes bob with a sine phase.
 * Right: an original hooded figure waits at the top while three bolts converge
 *        on its contact point. Impact sparks flicker there, and a vertical
 *        DARK SIDE meter follows WPM with a decaying 400 ms press surge.
 *
 * Motion: hero = bolt storm (hash-rebuilt jagged polylines — inherently
 * organic, no two frames alike). Support = DARK SIDE meter surge — ease-out
 * decay over 400ms (fast spike, gentle fall) replacing linear drain;
 * anticipation = impact spark contracts 1px for 100ms before each press
 * flare. Texture = palm charge motes (slow sine orbit) and bolt glow dots
 * (Bayer-dithered density by storm energy). All durations 100ms-quantized.
 *
 * The hand, hood, and all other artwork are original geometric pixel art.
 */
#include "oled_canvas.h"

#define BOLT_SEGMENTS   8u
#define BOLT_REBUILD_MS 70u
#define PRESS_SURGE_MS  400u
#define IMPACT_ANTIC_MS 100u

#define PALM_W 12
#define PALM_H 10
#define HOOD_W 20
#define HOOD_H 24

#define METER_X 53
#define METER_Y 45
#define METER_W 7
#define METER_H 64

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

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Original 12x10 open palm, row-major MSB-first 1bpp (two bytes per row). */
static const uint8_t PALM_MASK[PALM_H * 2] = {
    0x24, 0x80, /* ..#..#..#... */
    0x49, 0x20, /* .#..#..#..#. */
    0x49, 0x20, /* .#..#..#..#. */
    0xC9, 0x20, /* ##..#..#..#. */
    0x7F, 0xF0, /* .########### */
    0x3F, 0xC0, /* ..########.. */
    0x1F, 0x80, /* ...######... */
    0x1F, 0x80, /* ...######... */
    0x0F, 0x00, /* ....####.... */
    0x0F, 0x00  /* ....####.... */
};

/* Original 20x24 hooded target, row-major MSB-first 1bpp (three bytes/row). */
static const uint8_t HOOD_MASK[HOOD_H * 3] = {
    0x03, 0xF0, 0x00, /* ......######........ */
    0x0F, 0xFC, 0x00, /* ....##########...... */
    0x1F, 0xFE, 0x00, /* ...############..... */
    0x3F, 0xFF, 0x00, /* ..##############.... */
    0x3C, 0x0F, 0x00, /* ..####......####.... */
    0x78, 0x07, 0x80, /* .####........####... */
    0x70, 0x03, 0x80, /* .###..........###... */
    0x70, 0x03, 0x80, /* .###..........###... */
    0x70, 0x03, 0x80, /* .###..........###... */
    0x38, 0x07, 0x00, /* ..###........###.... */
    0x3C, 0x0F, 0x00, /* ..####......####.... */
    0x1F, 0xF8, 0x00, /* ...##########....... */
    0x0F, 0xF0, 0x00, /* ....########........ */
    0x1F, 0xF8, 0x00, /* ...##########....... */
    0x3F, 0xFC, 0x00, /* ..############...... */
    0x7F, 0xFE, 0x00, /* .##############..... */
    0xFF, 0xFF, 0xF0, /* #################### */
    0xFF, 0xFF, 0xF0, /* #################### */
    0x7F, 0xFF, 0xE0, /* .##################. */
    0x7F, 0xFF, 0xE0, /* .##################. */
    0x3F, 0xFF, 0xC0, /* ..################.. */
    0x3F, 0xFF, 0xC0, /* ..################.. */
    0x1F, 0xFF, 0x80, /* ...##############... */
    0x1F, 0xFF, 0x80  /* ...##############... */
};

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 16;
    return n;
}

static uint32_t bolt_hash(uint32_t tick, unsigned id, unsigned seg, uint32_t salt) {
    return hash32(tick * 2654435761u + (uint32_t)id * 97u +
                  (uint32_t)seg * 16u + salt);
}

/* Signed deterministic offset for one interior polyline vertex. */
static int bolt_offset(uint32_t tick, unsigned id, unsigned seg,
                       uint32_t salt, int amplitude) {
    if (amplitude < 1) return 0;
    uint32_t span = (uint32_t)(amplitude * 2 + 1);
    return (int)(bolt_hash(tick, id, seg, salt) % span) - amplitude;
}

/* Typing energy 0..8: faster typing and fresh presses intensify the storm. */
static int storm_energy(const kso_state_t *s) {
    int energy = (int)(s->wpm / 18u);
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age < PRESS_SURGE_MS) energy += 4;
    else if (age < 1400u) energy += 2;
    if (energy > 8) energy = 8;
    return energy;
}

static int abs_int(int v) {
    return v < 0 ? -v : v;
}

/* Isolated pixels, rather than a thick second line, make a dim 1-bit glow.
 * Motion: glow dot density scales with storm energy via Bayer dither —
 * low energy renders sparse dots, high energy fills in smoothly. */
static void bolt_glow(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                      uint32_t tick, unsigned id, unsigned seg, int energy) {
    uint32_t h = bolt_hash(tick, id, seg, 0x51u);
    /* Bayer-dithered glow: opacity scales 4..16 with energy 0..8. */
    int opacity = 4 + energy * 2;
    if (opacity > 16) opacity = 16;

    int mx = (x0 + x1) / 2;
    int my = (y0 + y1) / 2;
    int side = (h & 0x10u) != 0u ? 1 : -1;
    int dist = 2 + (int)((h >> 8) & 1u) + energy / 4;
    bool horizontal = abs_int(x1 - x0) > abs_int(y1 - y0);
    int gx = mx;
    int gy = my;
    if (horizontal) gy += side * dist;
    else gx += side * dist;
    if (dither_px(gx, gy, opacity)) kso_px(c, gx, gy, true);

    /* Fresh typing adds a second, opposite-side mote on some segments. */
    if (energy >= 6 && (h & 4u) != 0u) {
        int gx2 = horizontal ? mx : mx - side * dist;
        int gy2 = horizontal ? my - side * dist : my;
        if (dither_px(gx2, gy2, opacity)) kso_px(c, gx2, gy2, true);
    }
}

/* A short three-segment fork; its vertices use the same 70 ms hash tick. */
static void draw_fork(kso_canvas_t *c, int x0, int y0, int dx, int dy,
                      uint32_t tick, unsigned id, int energy) {
    int px = x0;
    int py = y0;
    for (unsigned seg = 1u; seg <= 3u; seg++) {
        int x = x0 + dx * (int)seg / 3;
        int y = y0 + dy * (int)seg / 3;
        if (seg < 3u) {
            int amplitude = 2 + energy / 2;
            x += bolt_offset(tick, id, seg, 0x21u, amplitude);
            y += bolt_offset(tick, id, seg, 0x22u, amplitude);
        }
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

/* Draw exactly eight main segments, with hash offsets at interior vertices. */
static void draw_bolt(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                      uint32_t tick, unsigned id, int energy,
                      unsigned fork_segment, int fork_direction) {
    int px = x0;
    int py = y0;
    int amplitude = 3 + energy;
    for (unsigned seg = 1u; seg <= BOLT_SEGMENTS; seg++) {
        int x = x0 + (x1 - x0) * (int)seg / (int)BOLT_SEGMENTS;
        int y = y0 + (y1 - y0) * (int)seg / (int)BOLT_SEGMENTS;
        if (seg < BOLT_SEGMENTS) {
            x += bolt_offset(tick, id, seg, 0x11u, amplitude);
            y += bolt_offset(tick, id, seg, 0x12u, 2 + energy / 2);
        }
        kso_line(c, px, py, x, y, true);
        bolt_glow(c, px, py, x, y, tick, id, seg, energy);
        if (seg == fork_segment) {
            int reach = 8 + energy;
            draw_fork(c, x, y, fork_direction * reach, -(7 + energy / 2),
                      tick, id + 32u, energy);
        }
        px = x;
        py = y;
    }
}

static int palm_bob(const kso_state_t *s) {
    return kso_sin32(s->now_ms / 240u) * 2 / 127;
}

/* Palm, wrist, emission node, and sine-orbiting charge motes. */
static void draw_palm(kso_canvas_t *c, int x, int y, int energy, uint32_t now_ms) {
    kso_line(c, x + 3, y + 8, x + 1, 127, true);
    kso_line(c, x + 8, y + 8, x + 10, 127, true);
    kso_fill_rect(c, x + 4, y + 8, 4, 127 - (y + 8), true);
    kso_blit_mask(c, x, y, PALM_W, PALM_H, PALM_MASK, true);
    kso_fill_circle(c, x + 6, y - 2, energy >= 6 ? 2 : 1, true);

    uint32_t tick = now_ms / BOLT_REBUILD_MS;
    for (unsigned i = 0u; i < 6u; i++) {
        uint32_t h = bolt_hash(tick, 70u + i, 0u, 0x61u);
        if ((h & 3u) == 0u) continue;
        uint32_t phase = now_ms / 180u + i * 5u;
        int dx = kso_sin32(phase) * (6 + energy / 2) / 127;
        int dy = kso_sin32(phase + 8u) * 4 / 127;
        kso_px(c, x + 6 + dx, y + dy, true);
    }
}

/* Hooded silhouette with a cleared face opening and subtle robe folds. */
static void draw_hood(kso_canvas_t *c, int x, int y, int energy, uint32_t tick) {
    kso_blit_mask(c, x, y, HOOD_W, HOOD_H, HOOD_MASK, true);
    kso_fill_rect(c, x + 6, y + 4, 6, 7, false);
    kso_vline(c, x + 7, y + 15, 8, false);
    kso_vline(c, x + 12, y + 15, 8, false);
    kso_fill_rect(c, x + 8, y + HOOD_H, 4, 3, true);

    uint32_t h = bolt_hash(tick, 90u, 0u, 0x71u);
    if ((h & 3u) != 0u) {
        kso_px(c, x + 7, y + 7, true);
        kso_px(c, x + 10, y + 7, true);
        if (energy >= 5) {
            kso_px(c, x + 7, y + 8, true);
            kso_px(c, x + 10, y + 8, true);
        }
    }
}

/* Hash-flickered radial impact sparks, plus a short press-driven cross flare.
 * Motion: 100ms anticipation — spark radius contracts 1px just before the
 * press flare peaks, then bursts outward (ease-out on the flare ray). */
static void impact_spark(kso_canvas_t *c, int cx, int cy, uint32_t tick,
                         int energy, uint32_t age) {
    uint32_t h = bolt_hash(tick, 80u, 0u, 0x81u);
    /* Anticipation: first 100ms after press, spark ring pulls in 1px. */
    int antic = age < IMPACT_ANTIC_MS ? -1 : 0;
    int radius = 2 + (int)(h % 3u) + energy / 3 + antic;
    if (radius < 1) radius = 1;
    for (unsigned i = 0u; i < 8u; i++) {
        uint32_t sample = bolt_hash(tick, 80u, i + 1u, 0x82u);
        if ((sample & 3u) == 0u) continue;
        uint32_t phase = i * 4u + (tick & 7u);
        int dx = kso_sin32(phase) * radius / 127;
        int dy = kso_sin32(phase + 8u) * radius / 127;
        kso_px(c, cx + dx, cy + dy, true);
        if (energy >= 5 && (i & 1u) == 0u) {
            kso_line(c, cx, cy, cx + dx * 2, cy + dy * 2, true);
        }
    }
    if ((h & 3u) != 0u) {
        kso_fill_circle(c, cx, cy, energy >= 6 ? 2 : 1, true);
    }
    if (age < PRESS_SURGE_MS && kso_sin32(age / 60u) > -40) {
        /* Ease-out on the flare ray: starts long, retracts quickly. */
        int p = (int)(age * 256u / PRESS_SURGE_MS);
        int ray = 4 + ((256 - ease_out(p)) * 4) / 256;
        kso_line(c, cx - ray, cy, cx + ray, cy, true);
        kso_line(c, cx, cy - ray, cx, cy + ray, true);
    }
}

/* Fixed-width WPM readout; uint8_t needs at most three decimal digits. */
static void draw_wpm(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char text[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, text, true);
}

/* Vertical segmented meter: WPM baseline plus a decaying 400 ms press boost.
 * Motion: surge decay uses ease-out (fast spike, gentle fall) rather than
 * linear drain — the meter feels like it has inertia. */
static void draw_dark_meter(kso_canvas_t *c, const kso_state_t *s) {
    const int inner_h = METER_H - 4;
    uint32_t level = (uint32_t)s->wpm * (uint32_t)inner_h / 255u;
    uint32_t age = s->now_ms - s->last_press_ms;
    bool surge = age < PRESS_SURGE_MS;
    if (surge) {
        /* Ease-out decay: boost starts full, decelerates to zero. */
        int p = (int)(age * 256u / PRESS_SURGE_MS);
        uint32_t boost = (uint32_t)((256 - ease_out(p)) * inner_h / 256);
        level += boost;
    }
    if (level > (uint32_t)inner_h) level = (uint32_t)inner_h;

    /* Clear the panel so incoming bolts do not obscure the gauge. */
    kso_fill_rect(c, METER_X, METER_Y, METER_W, METER_H, false);
    kso_rect(c, METER_X, METER_Y, METER_W, METER_H, true);
    for (int row = 0; row < (int)level; row++) {
        int y = METER_Y + METER_H - 2 - row;
        if ((row & 3) != 3 || surge) {
            kso_hline(c, METER_X + 2, y, METER_W - 4, true);
        }
    }
    for (int i = 0; i < 5; i++) {
        kso_hline(c, METER_X - 3, METER_Y + 5 + i * 12, 2, true);
    }
    if (surge && kso_sin32(age / 55u) > 0) {
        kso_hline(c, METER_X - 2, METER_Y - 3, METER_W + 4, true);
        kso_px(c, METER_X + METER_W / 2, METER_Y - 5, true);
    }

    /* Labels sit beside the vertical gauge, with a clean background. */
    kso_fill_rect(c, 27, 47, 25, 9, false);
    kso_fill_rect(c, 27, 57, 25, 9, false);
    kso_draw_text(c, 28, 49, "DARK", true);
    kso_draw_text(c, 28, 59, "SIDE", true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = storm_energy(s);
    uint32_t tick = s->now_ms / BOLT_REBUILD_MS;
    int palm_y = 106 + palm_bob(s);
    int origin_y = palm_y - 2;
    int sway = 2 + energy / 2;

    int left_x = 7 + kso_sin32(s->now_ms / 270u + 1u) * sway / 127;
    int mid_x = 32 + kso_sin32(s->now_ms / 270u + 9u) * sway / 127;
    int right_x = 57 + kso_sin32(s->now_ms / 270u + 17u) * sway / 127;

    /* Three independent eight-segment polylines; two carry fork branches. */
    draw_bolt(c, 32, origin_y, left_x, 26, tick, 1u, energy, 3u, -1);
    draw_bolt(c, 32, origin_y, mid_x, 19, tick, 2u, energy, 0u, 1);
    draw_bolt(c, 32, origin_y, right_x, 28, tick, 3u, energy, 5u, 1);
    draw_palm(c, 26, palm_y, energy, s->now_ms);

    kso_draw_text_centered(c, 32, 2, "FORCE", true);
    kso_draw_text_centered(c, 32, 11, "LIGHTNING", true);
    kso_draw_text(c, 2, 119, "WPM", true);
    draw_wpm(c, 44, 119, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = storm_energy(s);
    uint32_t tick = s->now_ms / BOLT_REBUILD_MS;
    int hood_y = 10 + kso_sin32(s->now_ms / 300u + 5u) * 2 / 127;
    int contact_x = 32;
    int contact_y = hood_y + HOOD_H + 2;
    int drift = 3 + energy / 3;

    int left_x = 3 + kso_sin32(s->now_ms / 230u + 3u) * drift / 127;
    int mid_x = 32 + kso_sin32(s->now_ms / 230u + 11u) * drift / 127;
    int right_x = 61 + kso_sin32(s->now_ms / 230u + 19u) * drift / 127;

    /* Incoming streams converge on the hooded target's contact point. */
    draw_bolt(c, left_x, 108, contact_x, contact_y, tick, 11u, energy, 3u, -1);
    draw_bolt(c, mid_x, 118, contact_x, contact_y, tick, 12u, energy, 0u, 1);
    draw_bolt(c, right_x, 108, contact_x, contact_y, tick, 13u, energy, 5u, 1);
    draw_hood(c, 22, hood_y, energy, tick);
    impact_spark(c, contact_x, contact_y, tick, energy,
                 s->now_ms - s->last_press_ms);
    draw_dark_meter(c, s);

    kso_draw_text_centered(c, 32, 1, "TARGET", true);
    kso_draw_text(c, 2, 119, "WPM", true);
    draw_wpm(c, 40, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
