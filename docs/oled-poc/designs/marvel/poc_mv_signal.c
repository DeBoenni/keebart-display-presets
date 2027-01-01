// Animation: balanced
/*
 * PoC 225 — "Hero Signal" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every frame is stateless and deterministic from now_ms and the state
 * snapshot. The original four-point star inside a flickering ring is generic
 * geometric pixel art, not a character design or an existing insignia.
 *
 * Left:  a night skyline and rooftop searchlight cast a sparse-dither cone
 *        toward the sine-swept emblem. Outlined cloud banks drift below it,
 *        while deterministic windows and stars twinkle above the city.
 * Right: a close-up of the drifting cloud band and projected emblem. Five
 *        signal-strength bars follow WPM; the layer number and current layer
 *        name remain fixed, centered readouts rather than scrolling text.
 *
 * Motion: decelerate (ease-out) on the searchlight lock; ease-in-out on the
 *         release. Hero = the 4 s beam lock (defocus anticipation, eased
 *         snap-on, hold, eased release); support = lock ring and emblem ring
 *         density; texture = cloud drift, star twinkle, window lights.
 *         Anticipation: the beam defocuses for 100 ms before each lock.
 *         Follow-through: a dotted lock ring expands and Bayer-fades for
 *         800 ms after the lock lands. Stagger: stars twinkle on per-star
 *         100 ms tick offsets (cap 500 ms). Fades use 4x4 Bayer dithering;
 *         all durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define SIGNAL_LOCK_MS 4000u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Easing on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
 * ordered dither simulates opacity on the 1-bit panel.
 * ------------------------------------------------------------------------ */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256) + 8u) * 128) / 127;
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Original 15x15 four-point star, row-major MSB-first 1bpp. */
static const uint8_t HERO_STAR[30] = {
    0x01, 0x00, /* .......#....... */
    0x01, 0x00, /* .......#....... */
    0x03, 0x80, /* ......###...... */
    0x03, 0x80, /* ......###...... */
    0x13, 0x90, /* ...#..###..#... */
    0x0F, 0xE0, /* ....#######.... */
    0x3F, 0xF8, /* ..###########.. */
    0xFF, 0xFE, /* ############### */
    0x3F, 0xF8, /* ..###########.. */
    0x0F, 0xE0, /* ....#######.... */
    0x13, 0x90, /* ...#..###..#... */
    0x03, 0x80, /* ......###...... */
    0x03, 0x80, /* ......###...... */
    0x01, 0x00, /* .......#....... */
    0x01, 0x00, /* .......#....... */
};

/* Sparse star pixels removed on alternate projector ticks. */
static const uint8_t HERO_STAR_CUTS[30] = {
    0x01, 0x00, /* .......#....... */
    0x00, 0x00, /* ............... */
    0x02, 0x00, /* ......#........ */
    0x00, 0x00, /* ............... */
    0x00, 0x00, /* ............... */
    0x00, 0x80, /* ........#...... */
    0x08, 0x10, /* ....#......#... */
    0x81, 0x02, /* #......#......# */
    0x10, 0x20, /* ...#......#.... */
    0x02, 0x00, /* ......#........ */
    0x00, 0x00, /* ............... */
    0x00, 0x00, /* ............... */
    0x00, 0x80, /* ........#...... */
    0x00, 0x00, /* ............... */
    0x01, 0x00, /* .......#....... */
};

static const int8_t BUILDINGS[7][3] = {
    {0, 8, 108}, {7, 11, 92}, {17, 9, 102}, {25, 11, 86},
    {35, 9, 98}, {43, 10, 90}, {52, 12, 106}
};

static const int8_t BAR_HEIGHTS[5] = {5, 8, 11, 14, 17};

/* Wrap one cloud center through a fixed span; all arithmetic is bounded. */
static int cloud_x(uint32_t now_ms, uint32_t step_ms, int span,
                   int spacing, int index) {
    int x = index * spacing - (int)((now_ms / step_ms) % (uint32_t)span);
    x %= span;
    if (x < 0) x += span;
    return x - 16;
}

/* Union of three circular puffs and a flat base, in cloud-local coordinates. */
static bool cloud_inside(int x, int y, int scale) {
    int side = 4 + scale;
    int middle = 6 + scale;
    int left_x = -7 - scale;
    int right_x = 7 + scale;
    int half_base = 10 + scale;
    int bottom = 5 + scale;

    if ((x - left_x) * (x - left_x) + (y - 1) * (y - 1) <= side * side) {
        return true;
    }
    if (x * x + (y + 2) * (y + 2) <= middle * middle) return true;
    if ((x - right_x) * (x - right_x) + (y - 1) * (y - 1) <= side * side) {
        return true;
    }
    return x >= -half_base && x <= half_base && y >= 1 && y <= bottom;
}

/* Cloud silhouette edge plus a stable sparse interior dither. */
static void cloud_outline(kso_canvas_t *c, int cx, int cy, int scale) {
    int extent = 15 + scale;
    for (int y = -10 - scale; y <= 6 + scale; y++) {
        for (int x = -extent; x <= extent; x++) {
            uint32_t h;
            bool edge;
            if (!cloud_inside(x, y, scale)) continue;
            edge = !cloud_inside(x - 1, y, scale) ||
                   !cloud_inside(x + 1, y, scale) ||
                   !cloud_inside(x, y - 1, scale) ||
                   !cloud_inside(x, y + 1, scale);
            h = ((uint32_t)(x + 32) * 2654435761u +
                 (uint32_t)(y + 16) * 97u) >> 24;
            if (edge || (h & 7u) == 0u) kso_px(c, cx + x, cy + y, true);
        }
    }
}

/* Searchlight lock timeline on a 4 s cycle: 100 ms defocus anticipation,
 * 400 ms ease-out snap-on, 2000 ms hold, 400 ms ease-in-out release.
 * Negative focus widens and thins the beam (the counter-move). */
static int signal_focus(uint32_t now_ms) {
    uint32_t phase = now_ms % SIGNAL_LOCK_MS;
    if (phase >= SIGNAL_LOCK_MS - 100u) return -64;
    if (phase < 400u) return ease_out((int)(phase * 256u / 400u));
    if (phase < 2400u) return 256;
    if (phase < 2800u) {
        return 256 - ease_in_out((int)((phase - 2400u) * 256u / 400u));
    }
    return 0;
}

/* A sparse cone with dotted edges; `focus` narrows and densifies the beam
 * as the searchlight locks on. The fill uses Bayer ordered dither. */
static void beam_cone(kso_canvas_t *c, int source_x, int source_y,
                      int target_x, int target_y, int focus) {
    int height = source_y - target_y;
    int level = 2 + focus * 14 / 256;
    if (height <= 0) return;
    if (level < 1) level = 1;
    if (level > 16) level = 16;

    for (int y = target_y; y <= source_y; y++) {
        int t = source_y - y;
        int center_x = source_x + (target_x - source_x) * t / height;
        int half_width = (1 + t * 13 / height) * (256 - focus / 2) / 256;
        if (half_width < 1) half_width = 1;
        for (int x = center_x - half_width; x <= center_x + half_width; x++) {
            bool edge = (x == center_x - half_width ||
                         x == center_x + half_width) && (y & 1) == 0;
            if (edge) kso_px(c, x, y, true);
            else dither_px(c, x, y, level);
        }
    }
}

/* Ring dropout and star cuts re-roll like a slightly unstable film projector.
 * `focus` densifies the ring while the searchlight is locked on. */
static void hero_emblem(kso_canvas_t *c, int cx, int cy, int radius,
                        uint32_t now_ms, uint32_t seed, int focus) {
    uint32_t tick = now_ms / 100u;
    int inner = radius - 1;
    int keep = 7 + focus / 64;

    kso_fill_circle(c, cx, cy, radius - 2, false);
    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) {
            int distance = dx * dx + dy * dy;
            uint32_t h;
            if (distance > radius * radius || distance < inner * inner) continue;
            h = ((uint32_t)(dx + radius + 1) * 2654435761u +
                 (uint32_t)(dy + radius + 1) * 97u + seed) >> 24;
            if ((int)((h & 7u) + tick) % 8 < keep) {
                kso_px(c, cx + dx, cy + dy, true);
            }
        }
    }

    kso_blit_mask(c, cx - 7, cy - 7, 15, 15, HERO_STAR, true);
    if (((tick + seed) & 3u) == 0u) {
        kso_blit_mask(c, cx - 7, cy - 7, 15, 15, HERO_STAR_CUTS, false);
    }
}

/* Follow-through: a dotted lock ring expands around the emblem and
 * Bayer-fades over 800 ms after the beam locks on. */
static void signal_lock_ring(kso_canvas_t *c, int cx, int cy, int r0,
                             uint32_t now_ms) {
    uint32_t phase = now_ms % SIGNAL_LOCK_MS;
    if (phase >= 800u) return;
    int grow = ease_out((int)(phase * 256u / 800u));
    int radius = r0 + grow * 8 / 256;
    int level = 16 - (int)(phase * 16u / 800u);
    for (uint32_t i = 0u; i < 32u; i += 2u) {
        dither_px(c, cx + kso_sin32(i) * radius / 127,
                  cy + kso_sin32(i + 8u) * radius / 127, level);
    }
}

static void star_field(kso_canvas_t *c, uint32_t now_ms) {
    for (unsigned i = 0; i < 14u; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 97u;
        int x = (int)((h >> 24) % 64u);
        int y = 12 + (int)((h >> 16) % 20u);
        /* Stagger: each star twinkles on its own 100 ms tick offset. */
        if (((now_ms / 200u + i % 5u) + i * 7u) % 5u != 0u) {
            kso_px(c, x, y, true);
            if (i % 5u == 0u) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
            }
        }
    }
}

static void skyline(kso_canvas_t *c, const kso_state_t *s) {
    for (unsigned i = 0; i < sizeof(BUILDINGS) / sizeof(BUILDINGS[0]); i++) {
        int x = BUILDINGS[i][0];
        int w = BUILDINGS[i][1];
        int top = BUILDINGS[i][2];
        kso_rect(c, x, top, w, 128 - top, true);

        if ((i & 1u) == 0u) kso_rect(c, x + 2, top - 3, w - 4, 3, true);
        if (i == 3u || i == 5u) {
            kso_vline(c, x + w / 2, top - 8, 8, true);
            kso_px(c, x + w / 2, top - 9, true);
        }

        for (int y = top + 4; y < 124; y += 5) {
            for (int wx = x + 2; wx < x + w - 2; wx += 4) {
                uint32_t h = (uint32_t)wx * 2654435761u +
                             (uint32_t)y * 97u + (uint32_t)s->layer * 13u;
                if (((h >> 24) & 3u) == 0u) {
                    kso_fill_rect(c, wx, y, 1, 2, true);
                }
            }
        }
    }

    /* Rooftop lamp housing sits on the second building. */
    kso_fill_rect(c, 10, 89, 5, 3, true);
    kso_px(c, 12, 88, true);
    kso_hline(c, 0, 126, 64, true);
}

static void draw_layer_tag(kso_canvas_t *c, uint8_t layer) {
    char text[5];
    int n = 1;
    text[0] = 'L';
    if (layer >= 100u) text[n++] = (char)('0' + (layer / 100u) % 10u);
    if (layer >= 10u) text[n++] = (char)('0' + (layer / 10u) % 10u);
    text[n++] = (char)('0' + layer % 10u);
    text[n] = '\0';
    kso_draw_text(c, 2, 14, text, true);
}

static void draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char text[4];
    text[0] = (char)('0' + (wpm / 100u) % 10u);
    text[1] = (char)('0' + (wpm / 10u) % 10u);
    text[2] = (char)('0' + wpm % 10u);
    text[3] = '\0';
    kso_draw_text(c, 44, 82, text, true);
}

static void signal_bars(kso_canvas_t *c, uint8_t wpm) {
    int level = ((int)wpm + 19) / 20;
    if (level > 5) level = 5;

    for (int i = 0; i < 5; i++) {
        int x = 5 + i * 11;
        int h = BAR_HEIGHTS[i];
        int y = 108 - h;
        kso_rect(c, x, y, 7, h, true);
        if (i < level) kso_fill_rect(c, x + 1, y + 1, 5, h - 2, true);
    }
    kso_hline(c, 3, 111, 58, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int focus = signal_focus(now);
    int emblem_x = 38 + kso_sin32(now / 600u) * 5 / 127;
    int emblem_y = 35 + kso_sin32(now / 900u + 8u) * 3 / 127;

    star_field(c, now);
    beam_cone(c, 12, 89, emblem_x, emblem_y, focus);

    for (int i = 0; i < 4; i++) {
        int x = cloud_x(now, 100u, 96, 24, i);
        int y = 60 + (i & 1) * 5 + kso_sin32(now / 1200u + (uint32_t)i * 5u) * 2 / 127;
        cloud_outline(c, x, y, 0);
    }

    hero_emblem(c, emblem_x, emblem_y, 12, now, 3u + (uint32_t)s->layer * 7u,
                focus);
    signal_lock_ring(c, emblem_x, emblem_y, 12, now);
    skyline(c, s);
    kso_draw_text_centered(c, 32, 2, "HERO", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int focus = signal_focus(now);
    int emblem_x = 32 + kso_sin32(now / 800u) * 2 / 127;
    int emblem_y = 42 + kso_sin32(now / 1100u + 5u) * 2 / 127;
    const char *layer_name = s->layer_name[0] ? s->layer_name : "BASE";

    for (int i = 0; i < 4; i++) {
        int x = cloud_x(now, 100u, 120, 30, i);
        int y = 45 + (i & 1) * 6 + kso_sin32(now / 1000u + (uint32_t)i * 6u) * 3 / 127;
        cloud_outline(c, x, y, 2);
    }
    for (int i = 0; i < 3; i++) {
        int x = cloud_x(now + 4000u, 100u, 96, 32, i);
        int y = 68 + (i & 1) * 3 + kso_sin32(now / 1400u + (uint32_t)i * 4u) * 2 / 127;
        cloud_outline(c, x, y, 1);
    }

    hero_emblem(c, emblem_x, emblem_y, 17, now, 11u + (uint32_t)s->layer * 7u,
                focus);
    signal_lock_ring(c, emblem_x, emblem_y, 17, now);
    kso_draw_text_centered(c, 32, 3, "SIGNAL", true);
    draw_layer_tag(c, s->layer);
    kso_draw_text(c, 2, 82, "WPM", true);
    draw_wpm(c, s->wpm);
    signal_bars(c, s->wpm);
    kso_draw_text_centered(c, 32, 119, layer_name, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
