// Animation: always
/*
 * PoC 50 — "Spirograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: quarter-circle arcs (turtle circle(r, 90)) recomposed every
 * frame. Inspired by TurtleAnimations legacy/golden_spirograph.py and
 * legacy/geometricRainbow_wheel.py (circle(40+i*5, 90) arcs with a fixed turn
 * per set), redrawn here as integer arc polylines.
 *
 * Left:  arc-flower — 8 quarter arcs around the centre; the flower rotates
 *        with now_ms while the petal radii grow in steps.
 * Right: ring-of-arcs wheel — 6 wider arcs centred on a small ring, spinning
 *        the opposite way, plus a set-step pip counter and the WPM readout.
 */
#include "oled_canvas.h"

/* 32-step sine phase for an angle in degrees: 360 deg == 32 steps. */
static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

static int sin_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg));
}

static int cos_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg + 90u));
}

/* Integer arc: polyline approximation of circle arc a0..a1 around (cx,cy). */
static void draw_arc(kso_canvas_t *c, int cx, int cy, int r, uint32_t a0, uint32_t a1) {
    if (r < 1) r = 1;
    int steps = 3 + r / 3;
    if (steps > 14) steps = 14;
    int sweep = (int)(a1 - a0);
    if (sweep <= 0) sweep += 360;
    int px = cx + r * cos_d(a0) / 127;
    int py = cy + r * sin_d(a0) / 127;
    for (int i = 1; i <= steps; i++) {
        uint32_t a = a0 + (uint32_t)(sweep * i / steps);
        int x = cx + r * cos_d(a) / 127;
        int y = cy + r * sin_d(a) / 127;
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 58;
    uint32_t rot = (s->now_ms / 40u) % 360u;
    uint32_t grow = (s->now_ms / 600u) % 5u;
    for (uint32_t i = 0; i < 8u; i++) {
        int r = 7 + (int)grow * 3 + (int)(i % 3u) * 2;   /* 7..26 */
        uint32_t a0 = rot + i * 45u;
        draw_arc(c, cx, cy, r, a0, a0 + 90u);
    }
    kso_fill_circle(c, cx, cy, 2, true);
    kso_draw_text_centered(c, 32, 4, "SPIRO", true);
    /* press pips along the bottom */
    uint32_t pips = (s->left_presses + s->right_presses) % 24u;
    for (uint32_t i = 0; i < pips; i++) {
        kso_fill_rect(c, 4 + (int)i * 2, 121, 1, 5, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 56;
    uint32_t rot = 360u - (s->now_ms / 55u) % 360u;    /* opposite spin */
    uint32_t set = (s->now_ms / 700u) % 10u;           /* wheel step 0..9 */
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t a = rot + i * 60u;
        int ax = cx + 13 * cos_d(a) / 127;
        int ay = cy + 13 * sin_d(a) / 127;
        int r = 7 + (int)(i % 3u) * 2;                /* 7..11 */
        draw_arc(c, ax, ay, r, a + 90u, a + 210u);     /* 120-degree arcs */
    }
    kso_fill_circle(c, cx, cy, 3, true);
    /* step pips: filled up to the current set */
    for (uint32_t i = 0; i < 10u; i++) {
        if (i <= set) kso_fill_rect(c, 7 + (int)i * 5, 104, 4, 4, true);
        else kso_rect(c, 7 + (int)i * 5, 104, 4, 4, true);
    }
    kso_draw_text_centered(c, 32, 2, "WHEEL", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 116, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
