// Animation: always
/*
 * PoC 53 — "Cardioid" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. Crescent cardioid after TurtleAnimations
 * legacy/crescent_cardioid.py: polar r = a*(1+cos(theta)) plus an inner twin
 * pen, integerized with kso_sin32 and drawn as polar polylines.
 *
 * Left:  rotating/growing crescent — outer cardioid plus inner twin at 3/5
 *        scale; the cusp direction spins with now_ms and the radius steps
 *        through a slow grow cycle.
 * Right: full cardioid at fixed scale whose cusp direction rotates, with a
 *        cusp arrow from the centre, a pen dot tracing the curve (advances
 *        every 5 ms, so the frame always changes within 300 ms) and the WPM
 *        digits along the bottom.
 */
#include "oled_canvas.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

static int sin_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg));
}

static int cos_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg + 90u));
}

/* Cardioid point: r = R*(1+cos(d-rot)), then polar to screen. */
static void cardio_pt(int cx, int cy, uint32_t R, uint32_t rot, uint32_t d, int *x, int *y) {
    int r = (int)R * (127 + cos_d(d + 720u - rot)) / 127;   /* 0..2R */
    *x = cx + r * cos_d(d) / 127;
    *y = cy + r * sin_d(d) / 127;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 56;
    uint32_t rot = (s->now_ms / 35u) % 360u;
    uint32_t R = 9u + ((s->now_ms / 800u) % 3u) * 3u;      /* 9..15 */
    int px, py;
    cardio_pt(cx, cy, R, rot, 0u, &px, &py);
    for (uint32_t d = 3u; d <= 360u; d += 3u) {
        int x, y;
        cardio_pt(cx, cy, R, rot, d, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    /* inner twin, mirrored cusp, 3/5 scale toward centre */
    cardio_pt(cx, cy, R, rot + 180u, 0u, &px, &py);
    for (uint32_t d = 6u; d <= 360u; d += 6u) {
        int x, y;
        cardio_pt(cx, cy, R, rot + 180u, d, &x, &y);
        x = cx + (x - cx) * 3 / 5;
        y = cy + (y - cy) * 3 / 5;
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    kso_fill_circle(c, cx, cy, 1, true);
    kso_draw_text_centered(c, 32, 4, "CRESCENT", true);
    kso_draw_text_centered(c, 32, 118, "CARDIOID", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 58;
    uint32_t rot = (s->now_ms / 15u) % 360u;
    uint32_t R = 15u;
    int px, py;
    cardio_pt(cx, cy, R, rot, 0u, &px, &py);
    for (uint32_t d = 2u; d <= 360u; d += 2u) {
        int x, y;
        cardio_pt(cx, cy, R, rot, d, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    /* cusp arrow: the dimple sits at angle rot+180 */
    kso_line(c, cx, cy,
             cx + 22 * cos_d(rot + 180u) / 127,
             cy + 22 * sin_d(rot + 180u) / 127, true);
    /* pen dot tracing the curve, angle advances every 5 ms */
    uint32_t pd = (s->now_ms / 5u) % 360u;
    int wx, wy;
    cardio_pt(cx, cy, R, rot, pd, &wx, &wy);
    kso_fill_circle(c, wx, wy, 2, true);
    kso_draw_text_centered(c, 32, 4, "CARDIOID", true);
    kso_draw_text(c, 2, 112, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 30, 112, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
