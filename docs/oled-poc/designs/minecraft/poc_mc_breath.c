// Animation: balanced
/*
 * PoC 967 — "Underwater Air" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. A simulated 40 s dive cycle derived from now_ms keeps the
 * HUD underwater for 30 s: ten air bubbles pop one by one with a ring
 * animation, depth grows, and a keypress surfaces the player so the row
 * refills. Past 30 s the air is empty and the drowning vignette blinks.
 *
 * Left:  animated water surface, ten draining bubble icons with pop rings,
 *        depth readout, rising micro-bubbles and an O2 air bar.
 * Right: drifting caustic dots, a vertical depth gauge, digital DEPTH/O2
 *        readouts, remaining-air pips and the drowning warning vignette.
 */
#include "oled_canvas.h"

#define BR_CYCLE_MS 40000u
#define BR_UNDER_MS 30000u
#define BR_POP_MS   600u

/* Original 5x5 bubble mask, row-major, MSB = leftmost pixel. */
static const uint8_t BR_BUBBLE[5] = {0x70, 0x88, 0x88, 0x88, 0x70};

typedef struct {
    uint32_t phase;    /* position inside the 40 s dive cycle */
    uint32_t depth_m;  /* 0..39 m */
    uint32_t air;      /* remaining bubbles 0..10 */
    bool surfaced;      /* a recent keypress refilled the air */
} br_model_t;

static uint32_t br_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static br_model_t br_model_of(const kso_state_t *s) {
    br_model_t m;
    m.phase = s->now_ms % BR_CYCLE_MS;
    uint32_t recent = s->now_ms - s->last_press_ms; /* wrap-safe */
    m.surfaced = recent < 1500u;
    m.depth_m = m.phase / 1000u;
    if (m.depth_m > 39u) m.depth_m = 39u;
    if (m.surfaced) m.air = 10u;
    else if (m.phase >= BR_UNDER_MS) m.air = 0u;
    else m.air = 10u - m.phase / 3000u;
    return m;
}

static void br_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

static void br_render_left(kso_canvas_t *c, const kso_state_t *s) {
    br_model_t m = br_model_of(s);

    /* Animated water surface. */
    for (int x = 0; x < 64; x++) {
        int y = 5 + kso_sin32(s->now_ms / 200u + (uint32_t)x / 2u) * 2 / 127;
        kso_px(c, x, y, true);
        if (m.surfaced) kso_px(c, x, y + 1, true);
    }

    kso_draw_text(c, 2, 12, "AIR", true);
    for (int i = 0; i < 10; i++) {
        int gx = 1 + i * 6;
        int cx = gx + 2, cy = 22;
        uint32_t pt = (10u - (uint32_t)i) * 3000u; /* this bubble's pop time */
        if (m.surfaced || m.phase < pt) {
            kso_blit_mask(c, gx, 20, 5, 5, BR_BUBBLE, true);
            kso_px(c, cx - 1, cy - 1, false); /* shine */
        } else if (m.phase < pt + BR_POP_MS) {
            /* Pop ring: grows then vanishes over BR_POP_MS. */
            int r = 1 + (int)((m.phase - pt) * 3u / BR_POP_MS);
            kso_fill_circle(c, cx, cy, r, true);
            if (r > 1) kso_fill_circle(c, cx, cy, r - 1, false);
            kso_px(c, cx + r, cy - r, true);
            kso_px(c, cx - r, cy + r, true);
        }
    }

    kso_draw_text(c, 2, 32, "DEPTH", true);
    br_draw_u32(c, 44, 32, m.depth_m);
    kso_draw_text(c, 56, 32, "M", true);
    if (m.surfaced) kso_draw_text_centered(c, 32, 42, "SURFACED", true);
    if (m.air == 0u && ((s->now_ms / 250u) & 1u) == 0u) {
        kso_draw_text_centered(c, 32, 52, "DROWNING", true);
    }

    /* Rising micro-bubbles in the water column. */
    for (int i = 0; i < 9; i++) {
        uint32_t ph = s->now_ms / 60u + (uint32_t)i * 31u;
        int y = 104 - (int)(ph % 56u);
        int x = 8 + (int)(((uint32_t)i * 17u) % 48u)
              + kso_sin32(s->now_ms / 260u + (uint32_t)i * 7u) * 3 / 127;
        kso_px(c, x, y, true);
        if ((i & 1) == 0) kso_px(c, x, y + 1, true);
    }

    kso_draw_text(c, 2, 108, "O2", true);
    kso_rect(c, 16, 108, 46, 9, true);
    kso_fill_rect(c, 17, 109, (int)(m.air * 4u), 7, true);
}

static void br_render_right(kso_canvas_t *c, const kso_state_t *s) {
    br_model_t m = br_model_of(s);

    /* Drifting caustic light dots. */
    for (int i = 0; i < 14; i++) {
        uint32_t h = br_hash((uint32_t)i * 2u + 1u);
        int x = 4 + (int)(h % 48u)
              + kso_sin32(s->now_ms / 400u + (uint32_t)i * 3u) * 3 / 127;
        int y = 6 + (int)(((h >> 8) + s->now_ms / 90u) % 96u);
        kso_px(c, x, y, true);
    }

    /* Vertical depth gauge on the right edge. */
    int gh = (int)(m.depth_m * 3u);
    if (gh > 100) gh = 100;
    kso_rect(c, 56, 16, 6, 104, true);
    if (gh > 0) kso_fill_rect(c, 57, 119 - gh, 4, gh, true);

    kso_draw_text(c, 2, 14, "DEPTH", true);
    br_draw_u32(c, 44, 14, m.depth_m);
    kso_draw_text(c, 2, 26, "O2", true);
    br_draw_u32(c, 20, 26, m.air);
    kso_draw_text(c, 32, 26, "/10", true);

    /* Remaining-air pips. */
    for (int i = 0; i < 10; i++) {
        int x = 4 + i * 5;
        if ((uint32_t)i < m.air) kso_fill_rect(c, x, 40, 3, 3, true);
        else kso_rect(c, x, 40, 3, 3, true);
    }

    /* Drowning warning vignette, blinking when air runs low. */
    if (m.air <= 3u && ((s->now_ms / 250u) & 1u) == 0u) {
        kso_rect(c, 0, 0, 64, 128, true);
        kso_fill_rect(c, 2, 2, 60, 124, false);
        kso_draw_text_centered(c, 32, 60, "DROWNING", true);
    }

    /* Expanding ring once the last bubble has popped. */
    if (m.air == 0u && m.phase >= BR_UNDER_MS) {
        uint32_t age = m.phase - BR_UNDER_MS;
        int r = 4 + (int)((age / 120u) % 12u);
        kso_fill_circle(c, 28, 80, r, true);
        if (r > 2) kso_fill_circle(c, 28, 80, r - 2, false);
    }

    kso_draw_text_centered(c, 28, 108, "BREATH", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) br_render_left(c, s);
    else br_render_right(c, s);
}
