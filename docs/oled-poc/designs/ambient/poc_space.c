// Animation: always
/*
 * PoC 930 — "Space Orbit Postcard" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a quiet, stateless orbital postcard drawn at ~10 fps. Every
 * pixel derives from now_ms and the state snapshot. A press within the last
 * 1.6 s makes the tether wave faster and wider; counters show four digits.
 *
 * Left:  hash-placed twinkling stars, a large filled planet crossed by a
 *        diagonal ring, a sine-path moon with front/back occlusion, and the
 *        left-half press counter.
 * Right: an original helmet/body/backpack astronaut, a gridded solar-panel
 *        satellite, a curved sine tether, live CSAG modifier keys, a WPM
 *        mission badge, and the right-half press counter.
 */
#include "oled_canvas.h"

#define SPACE_TYPING_MS 1600u
#define SPACE_TETHER_STEPS 16

/* Sparse deterministic stars; each has its own sine twinkle phase and rate. */
static void space_stars(kso_canvas_t *c, uint32_t now_ms, uint32_t seed, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 97u + seed;
        int x = 1 + (int)((h >> 24) % 62u);
        int y = 14 + (int)((h >> 16) % 88u);
        uint32_t phase = now_ms / (150u + (uint32_t)(i & 3) * 60u)
                       + (uint32_t)i * 5u + seed;
        int glow = kso_sin32(phase);
        if (glow > -35) {
            kso_px(c, x, y, true);
            if (glow > 115 && (i & 3) == 0) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* Unsigned decimal, no padding. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Fixed-width mission counter; the low four digits keep the badge bounded. */
static void draw_press_tag(kso_canvas_t *c, int cx, int y, char label, uint32_t presses) {
    char tag[6];
    uint32_t v = presses % 10000u;
    tag[0] = label;
    tag[1] = (char)('0' + (v / 1000u) % 10u);
    tag[2] = (char)('0' + (v / 100u) % 10u);
    tag[3] = (char)('0' + (v / 10u) % 10u);
    tag[4] = (char)('0' + v % 10u);
    tag[5] = '\0';
    kso_draw_text_centered(c, cx, y, tag, true);
}

/* Active modifiers are inverted pills; inactive modifier letters stay plain. */
static void draw_mods(kso_canvas_t *c, uint8_t mods) {
    static const char LABELS[] = "CSAG";
    for (int i = 0; i < 4; i++) {
        int x = 20 + i * 7;
        bool active = (mods & (uint8_t)(1u << i)) != 0u;
        if (active) kso_fill_rect(c, x - 1, 11, 7, 9, true);
        kso_draw_char(c, x, 12, LABELS[i], !active);
    }
}

/* Dotted elliptical orbit, using a quadrature sine for the vertical axis. */
static void orbit_path(kso_canvas_t *c) {
    for (uint32_t p = 0u; p < 32u; p += 2u) {
        int x = 32 + (kso_sin32(p) * 29) / 127;
        int y = 58 + (kso_sin32(p + 8u) * 36) / 127;
        kso_px(c, x, y, true);
    }
}

static void space_moon(kso_canvas_t *c, int x, int y) {
    kso_fill_circle(c, x, y, 3, true);
    kso_px(c, x - 1, y - 1, false);
    kso_px(c, x + 1, y + 1, false);
}

/* Filled disk with cleared craters and a two-line diagonal ring. */
static void space_planet(kso_canvas_t *c) {
    kso_fill_circle(c, 32, 58, 22, true);
    kso_fill_circle(c, 23, 49, 3, false);
    kso_fill_circle(c, 40, 67, 4, false);
    kso_fill_circle(c, 39, 45, 2, false);

    /* Bright outside the disk, carved dark where the ring crosses it. */
    kso_line(c, 1, 80, 13, 73, true);
    kso_line(c, 51, 49, 62, 42, true);
    kso_line(c, 1, 85, 13, 78, true);
    kso_line(c, 51, 54, 62, 47, true);
    kso_line(c, 13, 73, 51, 49, false);
    kso_line(c, 13, 78, 51, 54, false);
    kso_vline(c, 1, 80, 6, true);
    kso_vline(c, 62, 42, 6, true);
}

/* A connected polyline whose sine displacement vanishes at both endpoints. */
static void space_tether(kso_canvas_t *c, const kso_state_t *s,
                         int x0, int y0, int x1, int y1) {
    uint32_t age = s->now_ms - s->last_press_ms;
    bool typing = age < SPACE_TYPING_MS;
    uint32_t rate = typing ? 55u : 220u;
    int amplitude = typing ? 5 : 2;
    int old_x = x0;
    int old_y = y0;

    for (int i = 1; i <= SPACE_TETHER_STEPS; i++) {
        int envelope = i * (SPACE_TETHER_STEPS - i);
        int x = x0 + (x1 - x0) * i / SPACE_TETHER_STEPS;
        int y = y0 + (y1 - y0) * i / SPACE_TETHER_STEPS;
        int wave = kso_sin32(s->now_ms / rate + (uint32_t)i * 2u);
        y += wave * amplitude * envelope / (127 * 64);
        kso_line(c, old_x, old_y, x, y, true);
        old_x = x;
        old_y = y;
    }
}

/* Original tiny EVA suit: circle helmet, rect body, and rect backpack. */
static void space_astronaut(kso_canvas_t *c, int cx, int cy) {
    kso_rect(c, cx - 12, cy + 12, 5, 14, true);       /* backpack */
    kso_line(c, cx - 6, cy + 13, cx - 11, cy + 7, true);
    kso_line(c, cx + 6, cy + 13, cx + 11, cy + 22, true);
    kso_line(c, cx - 3, cy + 24, cx - 5, cy + 35, true);
    kso_line(c, cx + 3, cy + 24, cx + 5, cy + 35, true);
    kso_hline(c, cx - 7, cy + 35, 4, true);
    kso_hline(c, cx + 3, cy + 35, 4, true);

    kso_fill_rect(c, cx - 6, cy + 10, 13, 18, true);  /* body */
    kso_hline(c, cx - 6, cy + 22, 13, false);
    kso_fill_rect(c, cx - 2, cy + 13, 5, 4, false);   /* chest control */
    kso_px(c, cx - 1, cy + 14, true);
    kso_px(c, cx + 2, cy + 15, true);

    kso_fill_circle(c, cx, cy, 9, true);              /* helmet */
    kso_fill_circle(c, cx + 1, cy, 6, false);         /* visor */
    kso_px(c, cx - 2, cy - 3, true);
    kso_px(c, cx - 3, cy - 2, true);
}

/* Satellite with a rect body, two gridded panel rects, and a sine beacon. */
static void space_satellite(kso_canvas_t *c, int cx, int cy, uint32_t now_ms) {
    kso_fill_rect(c, cx - 19, cy - 4, 12, 9, true);
    kso_fill_rect(c, cx + 8, cy - 4, 9, 9, true);
    kso_vline(c, cx - 15, cy - 4, 9, false);
    kso_vline(c, cx - 11, cy - 4, 9, false);
    kso_vline(c, cx + 11, cy - 4, 9, false);
    kso_vline(c, cx + 14, cy - 4, 9, false);
    kso_hline(c, cx - 19, cy, 12, false);
    kso_hline(c, cx + 8, cy, 9, false);
    kso_hline(c, cx - 8, cy, 3, true);
    kso_hline(c, cx + 6, cy, 2, true);

    kso_rect(c, cx - 5, cy - 6, 11, 13, true);
    kso_fill_rect(c, cx - 2, cy - 2, 5, 5, true);
    kso_px(c, cx, cy, false);
    kso_line(c, cx, cy - 6, cx, cy - 13, true);
    kso_px(c, cx, cy - 13, true);
    if (kso_sin32(now_ms / 100u) > 0) {
        kso_px(c, cx - 1, cy - 13, true);
        kso_px(c, cx + 1, cy - 13, true);
        kso_px(c, cx, cy - 14, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms / 120u;
    int moon_x = 32 + (kso_sin32(phase) * 29) / 127;
    int moon_y = 58 + (kso_sin32(phase + 8u) * 36) / 127;
    bool behind = kso_sin32(phase + 8u) < 0;

    space_stars(c, s->now_ms, 0u, 14);
    orbit_path(c);
    if (behind) space_moon(c, moon_x, moon_y);
    space_planet(c);
    if (!behind) space_moon(c, moon_x, moon_y);

    kso_draw_text_centered(c, 32, 2, "ORBIT", true);
    kso_round_rect(c, 11, 110, 42, 16, 3, true);
    draw_press_tag(c, 32, 114, 'L', s->left_presses);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int astro_x = 17 + kso_sin32(s->now_ms / 700u + 4u) / 127;
    int astro_y = 38 + (kso_sin32(s->now_ms / 560u + 8u) * 2) / 127;
    int sat_x = 46 + kso_sin32(s->now_ms / 790u + 12u) / 127;
    int sat_y = 90 + (kso_sin32(s->now_ms / 610u + 2u) * 2) / 127;

    space_stars(c, s->now_ms, 41u, 11);
    space_tether(c, s, astro_x + 11, astro_y + 22, sat_x - 4, sat_y - 6);
    space_astronaut(c, astro_x, astro_y);
    space_satellite(c, sat_x, sat_y, s->now_ms);

    kso_draw_text_centered(c, 32, 2, "EVA-1", true);
    draw_mods(c, s->mods);
    kso_round_rect(c, 4, 104, 56, 22, 3, true);
    kso_draw_text(c, 9, 107, "WPM", true);
    draw_u32(c, 36, 107, s->wpm);
    draw_press_tag(c, 32, 116, 'R', s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
