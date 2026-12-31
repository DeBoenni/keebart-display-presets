// Animation: balanced
/*
 * PoC 54 — "Web Sling" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. Every frame is derived from now_ms and the state snapshot; no
 * persistent state is kept. WPM shortens the swing/climb period and a recent
 * press adds a temporary speed boost. The masked courier, visor and poses are
 * original geometric pixel art, with no franchise sprites or emblems.
 *
 * Left:  four rooftop silhouettes with hashed lit-window dither. A tiny
 *        masked figure follows a dotted pendulum arc; its straight web line
 *        alternates between the left and right rooftop anchors each half-swing.
 * Right: a steep zip line between two towers. The courier climbs hand over
 *        hand with alternating sine-driven reaches and a small body sway.
 *        A three-digit WPM readout sits at the bottom.
 */
#include "oled_canvas.h"

#define WEB_FLOOR_Y 114
#define WEB_ARC_BASE 118
#define WEB_ZIP_BOTTOM 92
#define WEB_ZIP_STEPS 64

/* Deterministic 8-bit hash for window lights and facade dither. */
static uint32_t web_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Higher WPM and a recent press both shorten the animation period. */
static uint32_t web_period(const kso_state_t *s) {
    uint32_t wpm = s->wpm;
    if (wpm > 120u) wpm = 120u;

    uint32_t period = 1500u - wpm * 5u;
    uint32_t age = s->now_ms - s->last_press_ms;
    if (s->last_press_ms != 0u && age < 1200u) {
        period -= 240u * (1200u - age) / 1200u;
    }
    if (period < 650u) period = 650u;
    return period;
}

/* Solid facade, dark window pockets, then deterministic lit-window pixels. */
static void web_building(kso_canvas_t *c, int x, int top, int w, uint32_t seed) {
    kso_fill_rect(c, x, top, w, WEB_FLOOR_Y - top, true);
    for (int wy = top + 4; wy < WEB_FLOOR_Y - 2; wy += 5) {
        for (int wx = x + 2; wx < x + w - 2; wx += 4) {
            uint32_t h = web_hash((uint32_t)(wx + wy * 64) + seed * 97u);
            kso_fill_rect(c, wx, wy, 2, 2, false);
            if ((h & 3u) != 0u) {
                int lx = wx + (int)((h >> 2) & 1u);
                int ly = wy + (int)((h >> 3) & 1u);
                kso_px(c, lx, ly, true);
            }
        }
    }
    kso_hline(c, x, top, w, true);
}

/* Original 8x10 masked courier: round head, plain tunic, split legs/feet. */
static const uint8_t WEB_FIGURE[10] = {
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x36, /* ..##.##. */
    0x63  /* .##..##. */
};

/* Dark underlays keep light foreground marks readable on solid facades. */
static void web_contrast_px(kso_canvas_t *c, int x, int y) {
    kso_fill_rect(c, x - 1, y - 1, 3, 3, false);
    kso_px(c, x, y, true);
}

static void web_contrast_dot(kso_canvas_t *c, int x, int y) {
    kso_fill_circle(c, x, y, 2, false);
    kso_fill_circle(c, x, y, 1, true);
}

static void web_contrast_line(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    kso_line(c, x0 - 1, y0, x1 - 1, y1, false);
    kso_line(c, x0 + 1, y0, x1 + 1, y1, false);
    kso_line(c, x0, y0 - 1, x1, y1 - 1, false);
    kso_line(c, x0, y0 + 1, x1, y1 + 1, false);
    kso_line(c, x0, y0, x1, y1, true);
}

static void web_draw_figure(kso_canvas_t *c, int x, int y) {
    /* A sprite-shaped dark outline works over both empty sky and lit walls. */
    for (int oy = -1; oy <= 1; oy++) {
        for (int ox = -1; ox <= 1; ox++) {
            if (ox != 0 || oy != 0) {
                kso_blit_mask(c, x - 4 + ox, y - 4 + oy, 8, 10, WEB_FIGURE, false);
            }
        }
    }
    kso_blit_mask(c, x - 4, y - 4, 8, 10, WEB_FIGURE, true);
    /* One narrow visor slit keeps the mask generic rather than iconic. */
    kso_hline(c, x - 2, y - 2, 4, false);
}

/* The two pendulum arcs meet at the centre, so anchor changes are continuous. */
static int web_arc_y(int x) {
    int dx = x < 32 ? 56 - x : x - 8;
    return WEB_ARC_BASE - dx * dx / 80;
}

static void web_draw_arc_trail(kso_canvas_t *c) {
    for (int x = 8; x <= 56; x += 4) {
        web_contrast_px(c, x, web_arc_y(x));
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "WEB SLING", true);

    web_building(c, 0, 68, 13, 1u);
    web_building(c, 12, 86, 14, 2u);
    web_building(c, 25, 78, 17, 3u);
    web_building(c, 41, 68, 23, 4u);
    web_draw_arc_trail(c);

    uint32_t period = web_period(s);
    uint32_t cycle_pos = s->now_ms % period;
    uint32_t phase = cycle_pos * 32u / period;
    int swing = kso_sin32(phase);
    int x = 32 + swing * 24 / 127;
    int y = web_arc_y(x);
    int anchor_x = cycle_pos < period / 2u ? 8 : 56;
    int hand_x = x + 4;
    int hand_y = y - 7;

    /* Straight web segment, raised arm and a trailing free arm. */
    web_contrast_line(c, anchor_x, 66, hand_x, hand_y);
    web_contrast_line(c, x + 2, y + 1, hand_x, hand_y);
    web_contrast_line(c, x - 2, y + 1, x - 6, y + 4);
    web_draw_figure(c, x, y);
    web_contrast_dot(c, anchor_x, 66);
    web_contrast_px(c, hand_x, hand_y);

    kso_hline(c, 0, 118, 64, true);
    kso_draw_text_centered(c, 32, 120, "SWING", true);
}

static int web_zip_x(int progress) {
    if (progress < 0) progress = 0;
    if (progress > WEB_ZIP_STEPS) progress = WEB_ZIP_STEPS;
    return 10 + 44 * progress / WEB_ZIP_STEPS;
}

static void web_draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char text[8] = "WPM 000";
    text[4] = (char)('0' + wpm / 100u);
    text[5] = (char)('0' + (wpm / 10u) % 10u);
    text[6] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, 120, text, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "ZIP VIEW", true);

    web_building(c, 1, 94, 13, 5u);
    web_building(c, 50, 30, 14, 6u);

    /* A steep line strung between the two rooftop anchors. */
    web_contrast_line(c, 10, WEB_ZIP_BOTTOM, 54, WEB_ZIP_BOTTOM - WEB_ZIP_STEPS);
    web_contrast_dot(c, 10, WEB_ZIP_BOTTOM);
    web_contrast_dot(c, 54, WEB_ZIP_BOTTOM - WEB_ZIP_STEPS);

    uint32_t zip_period = web_period(s) * 2u;
    uint32_t zip_pos = s->now_ms % zip_period;
    int progress = (int)(zip_pos * WEB_ZIP_STEPS / zip_period);
    int hx = web_zip_x(progress);
    int hy = WEB_ZIP_BOTTOM - progress;

    uint32_t wpm = s->wpm > 120u ? 120u : s->wpm;
    uint32_t hand_divisor = 18u - wpm / 16u;
    uint32_t hand_phase = s->now_ms / hand_divisor;
    bool reach = kso_sin32(hand_phase) >= 0;
    int sway = kso_sin32(hand_phase + 8u) * 2 / 127;
    int bx = hx - 3 + sway;
    int by = hy + 8;

    /* Alternating leading hands make the upward travel read as hand-over-hand. */
    int offset = reach ? 5 : -5;
    int left_progress = progress + offset;
    int right_progress = progress - offset;
    int left_x = web_zip_x(left_progress);
    int right_x = web_zip_x(right_progress);
    if (left_progress < 0) left_progress = 0;
    if (left_progress > WEB_ZIP_STEPS) left_progress = WEB_ZIP_STEPS;
    if (right_progress < 0) right_progress = 0;
    if (right_progress > WEB_ZIP_STEPS) right_progress = WEB_ZIP_STEPS;
    int left_y = WEB_ZIP_BOTTOM - left_progress;
    int right_y = WEB_ZIP_BOTTOM - right_progress;

    web_contrast_line(c, bx - 2, by - 1, left_x, left_y);
    web_contrast_line(c, bx + 2, by - 1, right_x, right_y);
    web_draw_figure(c, bx, by);
    web_contrast_dot(c, left_x, left_y);
    web_contrast_dot(c, right_x, right_y);

    kso_hline(c, 0, 118, 64, true);
    web_draw_wpm(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
