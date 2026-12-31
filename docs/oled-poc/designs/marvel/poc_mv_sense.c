// Animation: balanced
/*
 * PoC 225 — "Spider Sense" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. Every frame is derived from now_ms and the state snapshot; no
 * persistent mutable state is kept. WPM sets the baseline tingle density and
 * a recent press adds a boost that decays over one second.
 *
 * Left:  an original geometric sensor spider — a round ring body, eight
 *        mirrored angular legs and square feet — sits inside corner brackets.
 *        Hash-placed dots flicker around the display border and emblem halo.
 *        A segmented SENSE meter and WPM readout sit at the bottom.
 * Right: a full-screen tingle field with no emblem, a large segmented meter,
 *        and a centered TINGLING alert when intensity crosses its threshold.
 *        The all-original artwork uses only geometric lines, circles and a
 *        small plus-shaped spark mask; no franchise sprites or logos.
 */
#include "oled_canvas.h"

#define SENSE_PRESS_MS 1000u
#define SENSE_ALERT_AT 45
#define SENSE_FIELD_POINTS 160u
#define SENSE_HALO_POINTS 40u

/* Deterministic 8-bit hash for fixed placement and time-sliced flicker. */
static uint32_t sense_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* Intensity 0..100: WPM baseline plus a wrap-safe, one-second press spike. */
static int sense_intensity(const kso_state_t *s) {
    uint32_t wpm = s->wpm > 120u ? 120u : s->wpm;
    int level = (int)(wpm * 50u / 120u);
    uint32_t age = s->now_ms - s->last_press_ms;

    if (s->last_press_ms != 0u && age < SENSE_PRESS_MS) {
        level += (int)((SENSE_PRESS_MS - age) * 50u / SENSE_PRESS_MS);
    }
    if (level > 100) level = 100;
    return level;
}

/* Three-by-three original spark, row-major MSB-first 1bpp. */
static const uint8_t SENSE_SPARK[3] = {
    0x40, /* .#. */
    0xE0, /* ### */
    0x40  /* .#. */
};

static void sense_dot(kso_canvas_t *c, int x, int y, int level, uint32_t h) {
    if (level >= 65 && (h & 64u) != 0u) {
        kso_blit_mask(c, x - 1, y - 1, 3, 3, SENSE_SPARK, true);
    } else {
        kso_px(c, x, y, true);
    }
}

/* Fixed hash-placed candidates flicker as the 100 ms tick changes. */
static void sense_field(kso_canvas_t *c, const kso_state_t *s, int level,
                        bool border_only, uint32_t salt) {
    uint32_t tick = s->now_ms / 100u;
    int density = 4 + level * 60 / 100;

    for (uint32_t i = 0u; i < SENSE_FIELD_POINTS; i++) {
        uint32_t hp = sense_hash(i * 2u + salt);
        int x = (int)(hp & 63u);
        int y = (int)(sense_hash(i * 2u + 1u + salt) & 127u);
        uint32_t h;

        if (border_only && x >= 6 && x <= 57 && y >= 14 && y <= 97) continue;
        h = sense_hash(i * 19u + tick * 23u + salt);
        if ((int)(h & 63u) >= density) continue;
        sense_dot(c, x, y, level, h);
    }
}

/* Four open corners keep the emblem area readable without a solid border. */
static void sense_frame(kso_canvas_t *c) {
    kso_line(c, 3, 24, 3, 16, true);
    kso_line(c, 3, 16, 11, 16, true);
    kso_line(c, 60, 24, 60, 16, true);
    kso_line(c, 60, 16, 52, 16, true);
    kso_line(c, 3, 85, 3, 93, true);
    kso_line(c, 3, 93, 11, 93, true);
    kso_line(c, 60, 85, 60, 93, true);
    kso_line(c, 60, 93, 52, 93, true);
}

/* Right-side leg segments; mirroring these four makes eight angular legs. */
static const int8_t SENSE_LEGS[4][6] = {
    {4, -5, 10, -13, 17, -15},
    {6, -2, 14, -7, 21, -8},
    {6,  2, 14,  7, 21,  9},
    {4,  5, 10, 13, 17, 16}
};

/* Original sensor glyph: circular body, bent legs, square joints and feet. */
static void sense_emblem(kso_canvas_t *c, int cx, int cy) {
    for (int side = 0; side < 2; side++) {
        int sign = side == 0 ? 1 : -1;
        for (int leg = 0; leg < 4; leg++) {
            int x0 = cx + sign * SENSE_LEGS[leg][0];
            int y0 = cy + SENSE_LEGS[leg][1];
            int x1 = cx + sign * SENSE_LEGS[leg][2];
            int y1 = cy + SENSE_LEGS[leg][3];
            int x2 = cx + sign * SENSE_LEGS[leg][4];
            int y2 = cy + SENSE_LEGS[leg][5];

            kso_line(c, x0, y0, x1, y1, true);
            kso_line(c, x1, y1, x2, y2, true);
            kso_fill_rect(c, x1 - 1, y1 - 1, 2, 2, true);
            kso_fill_rect(c, x2 - 1, y2 - 1, 2, 2, true);
        }
    }
    kso_fill_circle(c, cx, cy, 7, true);
    kso_fill_circle(c, cx, cy, 4, false);
    kso_fill_circle(c, cx, cy, 2, true);
}

/* A slowly rotating sine-placed halo with independent hashed flicker. */
static void sense_halo(kso_canvas_t *c, const kso_state_t *s, int level) {
    uint32_t tick = s->now_ms / 100u;
    uint32_t turn = s->now_ms / 180u;
    int pulse = kso_sin32(s->now_ms / 140u) * 2 / 127;
    int density = 3 + level * 61 / 100;

    for (uint32_t i = 0u; i < SENSE_HALO_POINTS; i++) {
        uint32_t hp = sense_hash(i * 3u + 91u);
        uint32_t phase = (hp + turn) & 31u;
        int radius = 20 + (int)((hp >> 5) & 7u) + pulse;
        int x = 32 + kso_sin32(phase) * radius / 127;
        int y = 55 + kso_sin32(phase + 8u) * radius / 127;
        uint32_t h = sense_hash(i * 29u + tick * 11u + 17u);

        if ((int)(h & 63u) < density) sense_dot(c, x, y, level, h);
    }
}

static void sense_wpm(kso_canvas_t *c, uint8_t wpm, int y) {
    char text[8] = "WPM 000";
    text[4] = (char)('0' + (wpm / 100u) % 10u);
    text[5] = (char)('0' + (wpm / 10u) % 10u);
    text[6] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, y, text, true);
}

static void sense_meter(kso_canvas_t *c, int level, bool large) {
    int x = large ? 2 : 4;
    int y = large ? 106 : 109;
    int w = large ? 60 : 56;
    int h = large ? 13 : 9;
    int inner_x = x + (large ? 3 : 2);
    int inner_y = y + 3;
    int inner_w = w - (large ? 6 : 4);
    int inner_h = h - 6;
    int fill = level * inner_w / 100;

    if (large) {
        kso_round_rect(c, x, y, w, h, 2, true);
    } else {
        kso_rect(c, x, y, w, h, true);
    }
    if (fill > 0) kso_fill_rect(c, inner_x, inner_y, fill, inner_h, true);
    for (int tx = inner_x + 8; tx < inner_x + inner_w; tx += 8) {
        kso_vline(c, tx, inner_y, inner_h, false);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int level = sense_intensity(s);

    sense_field(c, s, level, true, 3u);
    sense_frame(c);
    sense_emblem(c, 32, 55);
    sense_halo(c, s, level);

    /* Clear only the UI plaques, leaving tingle pixels on the outer edges. */
    kso_fill_rect(c, 13, 0, 38, 12, false);
    kso_draw_text_centered(c, 32, 2, "SPIDER", true);
    kso_hline(c, 22, 11, 20, true);

    kso_fill_rect(c, 2, 98, 60, 30, false);
    kso_draw_text_centered(c, 32, 99, "SENSE", true);
    sense_meter(c, level, false);
    sense_wpm(c, s->wpm, 120);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int level = sense_intensity(s);

    sense_field(c, s, level, false, 71u);

    kso_fill_rect(c, 16, 0, 32, 12, false);
    kso_draw_text_centered(c, 32, 2, "SENSE", true);
    kso_hline(c, 22, 11, 20, true);

    /* A dark status plaque keeps the alert legible over the dense field. */
    kso_fill_round_rect(c, 2, 40, 60, 22, 4, false);
    if (level >= SENSE_ALERT_AT) {
        int lift = kso_sin32(s->now_ms / 120u) * 2 / 127;
        kso_round_rect(c, 2, 40, 60, 22, 4, true);
        kso_draw_text_centered(c, 32, 47 + lift, "TINGLING", true);
        kso_hline(c, 12, 57, 40, true);
    } else {
        kso_draw_text_centered(c, 32, 47, "CALM", true);
        for (int x = 12; x < 52; x += 4) kso_px(c, x, 57, true);
    }

    kso_fill_rect(c, 1, 94, 62, 34, false);
    kso_draw_text_centered(c, 32, 96, "INTENSITY", true);
    sense_meter(c, level, true);
    sense_wpm(c, s->wpm, 121);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
