// Animation: always
/*
 * PoC 53 — "Cardioid" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. Crescent cardioid after TurtleAnimations
 * legacy/crescent_cardioid.py: polar r = a*(1+cos(theta)) plus an inner twin
 * pen, integerized with kso_sin32 and drawn as polar polylines.
 *
 * Left:  rotating/growing crescent — outer cardioid plus inner twin at 3/5
 *        scale; the cusp direction spins with now_ms and the radius breathes
 *        through a slow eased cycle.
 * Right: full cardioid at fixed scale whose cusp direction rotates, with a
 *        cusp arrow from the centre, a pen dot tracing the curve (100 ms
 *        quantized steps) and the WPM digits along the bottom.
 *
 * Motion: the stepped radius cycle becomes an eased "breathing" cycle
 * (2700 ms, all boundaries multiples of 100 ms): 100 ms anticipation dip
 * (R-1) before each expansion, ease-out grow, 200 ms hold at full size,
 * ease-in-out shrink, 200 ms rest. Continuous cusp rotation stays linear
 * (ambient loop per spec; periods 12600 ms left / 5400 ms right, both
 * multiples of 100 ms). Hero: the breathing crescent (left) / the tracing
 * pen dot (right). Support: cusp arrow, WPM digits. Follow-through: the
 * inner twin breathes 100 ms behind the outer curve, and the pen dot
 * drags a 3-dot Bayer-dithered comet trail lagging 100/200/300 ms.
 * Anticipation (right): the pen dot holds one step back for the first
 * 100 ms of each 3600 ms trace cycle before launching.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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

/* Eased breathing radius, 2700 ms cycle (all boundaries multiples of 100 ms):
 * anticipation dip, ease-out grow, hold, ease-in-out shrink, rest. */
static uint32_t breath_R(uint32_t now) {
    uint32_t t = now % 2700u;
    if (t < 100u) return 8u;                                               /* anticipation */
    if (t < 1300u) return 9u + (uint32_t)(kmo_ease_out(t - 100u, 1200u) * 6 / 1000);
    if (t < 1500u) return 15u;                                             /* hold 200 ms */
    if (t < 2500u) return 15u - (uint32_t)(kmo_ease_in_out(t - 1500u, 1000u) * 6 / 1000);
    return 9u;                                                             /* rest 200 ms */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 56;
    uint32_t rot = (s->now_ms / 35u) % 360u;
    uint32_t R = breath_R(s->now_ms);
    int px, py;
    cardio_pt(cx, cy, R, rot, 0u, &px, &py);
    for (uint32_t d = 3u; d <= 360u; d += 3u) {
        int x, y;
        cardio_pt(cx, cy, R, rot, d, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    /* Inner twin, mirrored cusp, 3/5 scale toward centre; breathes 100 ms
     * behind the outer curve (follow-through). */
    uint32_t Ri = breath_R(s->now_ms - 100u);
    cardio_pt(cx, cy, Ri, rot + 180u, 0u, &px, &py);
    for (uint32_t d = 6u; d <= 360u; d += 6u) {
        int x, y;
        cardio_pt(cx, cy, Ri, rot + 180u, d, &x, &y);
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
    /* Pen dot: 3600 ms trace cycle, 100 ms quantized steps (10 deg/frame).
     * Anticipation: holds one step back for the first 100 ms of a cycle. */
    uint32_t cyc = s->now_ms % 3600u;
    uint32_t pd = (cyc / 100u) * 10u;
    if (cyc < 100u) pd = 350u;
    /* Follow-through: comet trail lagging 100/200/300 ms, Bayer-faded. */
    static const int trail_level[3] = {10, 6, 3};
    for (int i = 0; i < 3; i++) {
        uint32_t td = (pd + 360u - (uint32_t)(i + 1) * 10u) % 360u;
        int tx, ty;
        cardio_pt(cx, cy, R, rot, td, &tx, &ty);
        kmo_dither_px(c, tx, ty, trail_level[i]);
    }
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
