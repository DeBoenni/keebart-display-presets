// Animation: balanced
/*
 * PoC 205 — "Beehive" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left: a skep hive with an entrance arch and 6 bees on
 * elliptical orbits around the entrance (orbit speed = wpm, 2-frame wing
 * buzz). Right: a 4x3 honeycomb whose cells fill one-by-one with total
 * presses; within 2 s after a press a bee performs a waggle dance (figure-8)
 * above the comb.
 *
 * Left:  skep (stacked coils), entrance arch, 6 orbiting bees, ground,
 *        WPM readout.
 * Right: honeycomb 4x3 filled by press count with a shimmer on filled cells,
 *        waggle-dance bee after a recent press, press + WPM readout.
 */
#include "oled_canvas.h"

/* 1 while the last press is within window_ms, else 0 (wrap-safe). */
static int recent_of(const kso_state_t *s, uint32_t window_ms) {
    if (s->last_press_ms == 0u) return 0;
    if (s->now_ms < s->last_press_ms) return 0;
    return (s->now_ms - s->last_press_ms) <= window_ms ? 1 : 0;
}

/* Orbit period in ms from wpm: faster typing, faster orbits. */
static int orbit_period(int wpm) {
    int p = 2200 - wpm * 14;
    if (p < 700) p = 700;
    return p;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Bee: 3x2 body blob plus a 2-frame buzzing wing. */
static void bee(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    kso_fill_rect(c, x - 1, y - 1, 3, 2, true);
    kso_px(c, x, y + 1, true);
    if (((now_ms / 70u) & 1u) == 0u) kso_px(c, x, y - 2, true);
    else kso_px(c, x + 1, y - 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "HIVE", true);
    /* skep: stacked coils */
    for (int i = 0; i < 6; i++) {
        int w = 22 + i * 7;
        int x = 32 - w / 2;
        int y = 30 + i * 6;
        kso_round_rect(c, x, y, w, 6, 3, true);
        kso_hline(c, x + 4, y + 3, w - 8, true);
    }
    /* entrance arch */
    kso_fill_round_rect(c, 27, 62, 10, 8, 4, true);
    kso_fill_round_rect(c, 29, 64, 6, 6, 3, false);
    /* ground + grass */
    kso_hline(c, 0, 72, 64, true);
    for (int i = 0; i < 5; i++) {
        int gx = 4 + i * 13 + (int)((s->now_ms / 900u + (uint32_t)i) % 3u);
        kso_vline(c, gx, 73, 3 + (i % 2) * 2, true);
    }
    /* 6 bees on elliptical orbits around the entrance (32, 64) */
    int period = orbit_period((int)s->wpm);
    uint32_t step = (uint32_t)period / 32u;
    if (step == 0u) step = 1u;
    for (int i = 0; i < 6; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 555u;
        int rx = 12 + (int)((n >> 8) % 15u);    /* 12..26 */
        int ry = 5 + (int)((n >> 16) % 6u);     /* 5..10 */
        uint32_t ang = (s->now_ms / step + (uint32_t)i * 11u) & 31u;
        int bx = 32 + (kso_sin32(ang) * rx) / 127;
        int by = 64 + (kso_sin32(ang + 8u) * ry) / 127;
        bee(c, bx, by, s->now_ms);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

/* Hex cell, pointy-top, circumradius r; filled = full of honey. */
static void hex_cell(kso_canvas_t *c, int cx, int cy, int r, int filled) {
    if (r < 2) return;
    int w = r * 3 / 4;
    if (w < 1) w = 1;
    if (filled) {
        for (int dy = -r; dy <= r; dy++) {
            int ay = dy < 0 ? -dy : dy;
            int hw = (ay > r / 2) ? (2 * w * (r - ay)) / r : w;
            kso_hline(c, cx - hw, cy + dy, 2 * hw + 1, true);
        }
    } else {
        kso_line(c, cx, cy - r, cx + w, cy - r / 2, true);
        kso_line(c, cx + w, cy - r / 2, cx + w, cy + r / 2, true);
        kso_line(c, cx + w, cy + r / 2, cx, cy + r, true);
        kso_line(c, cx, cy + r, cx - w, cy + r / 2, true);
        kso_line(c, cx - w, cy + r / 2, cx - w, cy - r / 2, true);
        kso_line(c, cx - w, cy - r / 2, cx, cy - r, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "HONEY", true);
    uint32_t total = s->left_presses + s->right_presses;
    int n = total > 12u ? 12 : (int)total;
    /* 4x3 honeycomb, cells fill one-by-one with total presses */
    for (int row = 0; row < 3; row++) {
        for (int col = 0; col < 4; col++) {
            int idx = row * 4 + col;
            int cx = 9 + col * 12 + ((row & 1) ? 6 : 0);
            int cy = 34 + row * 10;
            int filled = idx < n;
            hex_cell(c, cx, cy, 7, filled);
            /* shimmer on filled cells */
            if (filled && ((s->now_ms / 260u + (uint32_t)idx) % 6u) == 0u) {
                kso_px(c, cx, cy - 8, true);
            }
        }
    }
    /* waggle dance: figure-8 above the comb for 2 s after a press */
    if (recent_of(s, 2000u)) {
        uint32_t tt = s->now_ms / 70u;
        int wx = 32 + (kso_sin32(tt) * 9) / 127;
        int wy = 16 + (kso_sin32(tt * 2u) * 4) / 127;
        bee(c, wx, wy, s->now_ms);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "P", true);
    draw_u32(c, 10, 120, total);
    kso_draw_text(c, 40, 120, "W", true);
    draw_u32(c, 48, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
