// Animation: always
/*
 * PoC 54 — "Trench Run" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: an original geometric homage to a battle-station trench run.
 * Everything is derived from now_ms and the state snapshot; WPM scales the
 * approach speed and a recent key press launches a return turbolaser bolt.
 *
 * Left:  first-person trench with converging floor/ceiling lines, five
 *        rectangular ribs rushing past, incoming streaks, a fixed reticle,
 *        and a flashing PULL UP warning near the end of each approach.
 * Right: tactical map with a curved station limb, a vertical trench channel,
 *        a descending fighter marker, countdown range, and a blinking lock.
 */
#include "oled_canvas.h"

#define VP_X 32
#define VP_Y 64
#define TRENCH_CYCLE 16384u
#define WARN_PHASE (TRENCH_CYCLE * 3u / 4u)
#define BOLT_CYCLE 3000u
#define PRESS_BOLT_MS 1000u

/* Original generic swept-wing marker, not a reproduced film sprite. */
static const uint8_t FIGHTER[5] = {
    0x20,   /* ..#.. */
    0x38,   /* .###. */
    0xF8,   /* ##### */
    0x50,   /* .#.#. */
    0x88    /* #...# */
};

static uint32_t approach_speed(const kso_state_t *s) {
    return 2u + (uint32_t)s->wpm / 16u;
}

/* Fixed-width unsigned readout for values 0..999. */
static void draw_3_digits(kso_canvas_t *c, int x, int y, uint32_t v) {
    v %= 1000u;
    kso_draw_char(c, x, y, (char)('0' + (v / 100u)), true);
    kso_draw_char(c, x + 6, y, (char)('0' + (v / 10u) % 10u), true);
    kso_draw_char(c, x + 12, y, (char)('0' + v % 10u), true);
}

static void draw_trench_frame(kso_canvas_t *c) {
    /* These rays meet the corners of the perspective rib rectangles. */
    kso_line(c, 0, 21, VP_X, VP_Y, true);
    kso_line(c, 63, 21, VP_X, VP_Y, true);
    kso_line(c, 0, 107, VP_X, VP_Y, true);
    kso_line(c, 63, 107, VP_X, VP_Y, true);
}

static void draw_ribs(kso_canvas_t *c, uint32_t travel) {
    for (int i = 0; i < 5; i++) {
        uint32_t phase = (travel + (uint32_t)i * (TRENCH_CYCLE / 5u)) % TRENCH_CYCLE;
        uint32_t z = phase >> 6;             /* 0..255 through the approach */
        uint32_t q = 16u + ((z * z) >> 8);  /* quadratic perspective growth */
        int half_w = (int)((56u * q) >> 8);
        int half_h = (int)((76u * q) >> 8);
        kso_rect(c, VP_X - half_w, VP_Y - half_h,
                 2 * half_w + 1, 2 * half_h + 1, true);
    }
}

/* Incoming bolts grow and streak outward from the vanishing point. */
static void draw_ambient_bolts(kso_canvas_t *c, uint32_t now_ms) {
    for (int i = 0; i < 3; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 97u;
        int lane = (int)((h >> 24) % 41u) - 20;
        uint32_t phase = (now_ms * (2u + (uint32_t)i) + (h >> 8)) % BOLT_CYCLE;
        uint32_t tail = phase > 180u ? phase - 180u : 0u;
        int p = (int)phase;
        int t = (int)tail;
        int x = VP_X + lane * p / 3000;
        int y = VP_Y + (int)(phase * 60u / BOLT_CYCLE);
        int tail_x = VP_X + lane * t / 3000;
        int tail_y = VP_Y + (int)(tail * 60u / BOLT_CYCLE);
        kso_line(c, tail_x, tail_y, x, y, true);
        if (phase > 2400u) kso_fill_circle(c, x, y, 1, true);
        else kso_px(c, x, y, true);
    }
}

/* A press fires a fresh bolt from the viewer toward the vanishing point. */
static void draw_press_bolt(kso_canvas_t *c, const kso_state_t *s) {
    if (s->last_press_ms == 0u) return;
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age >= PRESS_BOLT_MS) return;
    uint32_t tail_age = age > 160u ? age - 160u : 0u;
    int y = 118 - (int)(age * 54u / PRESS_BOLT_MS);
    int tail_y = 118 - (int)(tail_age * 54u / PRESS_BOLT_MS);
    kso_line(c, VP_X, tail_y, VP_X, y, true);
    kso_fill_circle(c, VP_X, y, 1, true);
}

static void draw_reticle(kso_canvas_t *c) {
    /* Eight sine-placed ring points and four fixed gunsight radials. */
    for (uint32_t p = 0; p < 32u; p += 4u) {
        int dx = kso_sin32(p) * 5 / 127;
        int dy = kso_sin32(p + 8u) * 5 / 127;
        kso_px(c, VP_X + dx, VP_Y + dy, true);
    }
    kso_hline(c, 20, VP_Y, 8, true);
    kso_hline(c, 37, VP_Y, 8, true);
    kso_vline(c, VP_X, 52, 8, true);
    kso_vline(c, VP_X, 69, 8, true);
    kso_fill_circle(c, VP_X, VP_Y, 1, true);
}

static void draw_warning(kso_canvas_t *c, uint32_t now_ms, uint32_t lead) {
    if (lead < WARN_PHASE || kso_sin32(now_ms / 8u) < 0) return;
    kso_fill_rect(c, 8, 88, 48, 13, false);
    kso_rect(c, 8, 88, 48, 13, true);
    kso_draw_text_centered(c, 32, 91, "PULL UP", true);
}

static void draw_station_limb(kso_canvas_t *c) {
    /* One half-sine makes an original curved station horizon across the top. */
    for (int x = 0; x < 64; x++) {
        uint32_t phase = (uint32_t)(x * 16 / 63);
        int y = 14 - (kso_sin32(phase) * 12) / 127;
        kso_px(c, x, y, true);
        if ((x & 3) == 0) kso_px(c, x, y + 2, true);
    }
}

static void draw_diamond(kso_canvas_t *c, int cx, int cy, int r) {
    kso_line(c, cx, cy - r, cx + r, cy, true);
    kso_line(c, cx + r, cy, cx, cy + r, true);
    kso_line(c, cx, cy + r, cx - r, cy, true);
    kso_line(c, cx - r, cy, cx, cy - r, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t travel = s->now_ms * approach_speed(s);
    uint32_t lead = travel % TRENCH_CYCLE;

    draw_trench_frame(c);
    draw_ribs(c, travel);
    draw_ambient_bolts(c, s->now_ms);
    draw_press_bolt(c, s);
    draw_reticle(c);
    draw_warning(c, s->now_ms, lead);

    /* Keep the instrument labels readable over the nearest ribs. */
    kso_fill_rect(c, 0, 0, 64, 11, false);
    kso_draw_text_centered(c, 32, 2, "TRENCH RUN", true);
    kso_hline(c, 2, 114, 60, true);
    kso_fill_rect(c, 0, 116, 64, 12, false);
    kso_draw_text(c, 2, 118, "WPM", true);
    draw_3_digits(c, 42, 118, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t lead = (s->now_ms * approach_speed(s)) % TRENCH_CYCLE;
    draw_station_limb(c);
    kso_draw_text_centered(c, 32, 18, "TACTICAL", true);

    /* Vertical trench channel with short rib ticks on both walls. */
    kso_vline(c, 18, 32, 72, true);
    kso_vline(c, 45, 32, 72, true);
    for (int y = 38; y <= 98; y += 10) {
        kso_hline(c, 18, y, 7, true);
        kso_hline(c, 39, y, 7, true);
    }

    int fighter_y = 36 + (int)(lead * 58u / (TRENCH_CYCLE - 1u));
    kso_blit_mask(c, 30, fighter_y - 2, 5, 5, FIGHTER, true);

    uint32_t flash_scale = lead >= WARN_PHASE ? 5u : 16u;
    if (kso_sin32(s->now_ms / flash_scale) >= 0) {
        draw_diamond(c, 32, 94, 5);
        kso_draw_text_centered(c, 32, 104, "LOCK", true);
    }

    uint32_t range = 999u - (lead * 999u) / (TRENCH_CYCLE - 1u);
    kso_hline(c, 4, 114, 56, true);
    kso_draw_text(c, 4, 118, "RNG", true);
    draw_3_digits(c, 42, 118, range);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
