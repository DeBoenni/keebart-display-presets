// Animation: always
/*
 * PoC 955 — "Minecart Hill" (OLED 64x128, Sofle Choc Pro).
 * Left:  a minecart with spinning spoked wheels rolls a rail that climbs a
 *        parabola hill and drops back down; cart speed equals wpm px/s and the
 *        cart wraps around the track each lap.
 * Right: a junction switch whose active branch alternates every lap, with a
 *        small cart riding the chosen branch plus SPD/LP readouts.
 *
 * Motion: cart body bobs on a sine (secondary follow-through — wheels stay
 * locked to the rail, tub rattles ±2px). Junction switch arm eases to the new
 * branch over 200ms at each lap boundary (kmo_ease_in_out), and the branch
 * emphasis crossfades through the 4x4 Bayer matrix (kmo_dither_px) over the
 * same 200 ms instead of snapping between solid and dotted.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define MC_TRACK  76
#define MC_HX0    12
#define MC_HX1    52
#define MC_HH     26
#define MC_RAIL_Y 100

/* Rail height: flat, parabola hill between MC_HX0..MC_HX1, flat again. */
static int mc_rail_y(int x) {
    if (x <= MC_HX0 || x >= MC_HX1) return MC_RAIL_Y;
    int t = x - MC_HX0;
    int span = MC_HX1 - MC_HX0;
    return MC_RAIL_Y - t * (span - t) * MC_HH / (span * span / 4);
}

/* Total px travelled; speed equals wpm px/s, computed without overflow. */
static uint32_t mc_travel(const kso_state_t *s) {
    uint32_t v = s->wpm;
    return (s->now_ms / 1000u) * v + (s->now_ms % 1000u) * v / 1000u;
}

static void mc_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

/* Spoked wheel: ring, hub, and two spokes rotated by the spin phase. */
static void mc_wheel(kso_canvas_t *c, int wx, int wy, uint32_t spin) {
    kso_fill_circle(c, wx, wy, 3, true);
    kso_fill_circle(c, wx, wy, 2, false);
    kso_px(c, wx, wy, true);
    for (int k = 0; k < 2; k++) {
        uint32_t a = spin + (uint32_t)k * 16u;
        int dx = kso_sin32(a) * 2 / 127;
        int dy = kso_sin32(a + 8u) * 2 / 127;
        kso_line(c, wx, wy, wx + dx, wy + dy, true);
    }
}

/* Blocky cart: slanted tub, coal heap, two wheels touching the rail.
 * `bob` vertically offsets the body only — wheels stay locked to the rail. */
static void mc_cart(kso_canvas_t *c, int cx, int cy, uint32_t spin, int bob) {
    int by = cy + bob;
    kso_hline(c, cx, by - 16, 18, true);
    kso_line(c, cx, by - 16, cx + 2, by - 6, true);
    kso_line(c, cx + 17, by - 16, cx + 15, by - 6, true);
    kso_hline(c, cx + 2, by - 6, 14, true);
    kso_px(c, cx + 7, by - 17, true);
    kso_px(c, cx + 9, by - 18, true);
    kso_px(c, cx + 11, by - 17, true);
    mc_wheel(c, cx + 5, cy - 3, spin);
    mc_wheel(c, cx + 13, cy - 3, spin);
}

static void mc_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t travel = mc_travel(s);
    int cx = s->wpm == 0u ? 8 : (int)(travel % MC_TRACK) - 6;
    int ccx = cx + 9;
    if (ccx < 0) ccx = 0;
    if (ccx > 63) ccx = 63;
    int cy = mc_rail_y(ccx);

    for (int x = 0; x < 64; x++) {
        int y = mc_rail_y(x);
        kso_px(c, x, y, true);
        kso_px(c, x, y + 1, true);
        if ((x & 3) == 0) kso_vline(c, x, y + 2, 3, true);
    }
    /* Cart body bob: ±2px sine rattle at ~12Hz — secondary follow-through.
     * Wheels stay locked to the rail; only the tub bounces. */
    int bob = s->wpm == 0u ? 0 : kso_sin32((s->now_ms / 80u) & 31u) * 2 / 127;
    mc_cart(c, cx, cy, (s->now_ms / 40u) & 31u, bob);

    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text_centered(c, 32, 3, "MINECART", true);

    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 116, "LAP", true);
    mc_draw_u32(c, 20, 116, travel / MC_TRACK);
}

static void mc_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t travel = mc_travel(s);
    uint32_t lap = travel / MC_TRACK;
    int up = (lap & 1u) == 0u;
    int frac = (int)((travel % MC_TRACK) * 32u / MC_TRACK);

    /* Main line into the junction frog at x=30. */
    kso_hline(c, 0, 90, 31, true);
    for (int x = 2; x < 30; x += 4) kso_vline(c, x, 91, 3, true);

    /* Switch progress 0..1000 over the 200 ms after each lap boundary;
     * drives both the arm ease and the Bayer branch crossfade. */
    int sw = 1000;
    if (lap != 0u && s->wpm != 0u) {
        uint32_t ms_into = (travel % MC_TRACK) * 1000u / s->wpm;
        sw = kmo_ease_in_out(ms_into, 200u);
    }

    /* Two branches; emphasis crossfades through the Bayer matrix over the
     * 200 ms after each lap boundary (active 8→16, inactive 16→8 density;
     * was a binary solid/dotted snap). */
    int up_lvl = up ? 8 + sw * 8 / 1000 : 16 - sw * 8 / 1000;
    int dn_lvl = up ? 16 - sw * 8 / 1000 : 8 + sw * 8 / 1000;
    for (int t = 0; t <= 32; t++) {
        int x = 30 + t;
        int yu = 90 - t;
        int yd = 90 + t;
        kmo_dither_px(c, x, yu, up_lvl);
        kmo_dither_px(c, x, yu + 1, up_lvl);
        kmo_dither_px(c, x, yd, dn_lvl);
        kmo_dither_px(c, x, yd + 1, dn_lvl);
    }

    /* Switch stand with the arm easing to the active branch over 200ms
     * at each lap boundary (ease-in-out repositioning move). */
    int from_ey = up ? 89 : 75;
    int to_ey = up ? 75 : 89;
    int ey = from_ey + (to_ey - from_ey) * sw / 1000;
    kso_vline(c, 30, 80, 10, true);
    kso_line(c, 30, 82, 41, ey, true);
    kso_fill_circle(c, 41, ey, 2, true);

    /* Small cart riding the active branch. */
    int bx = 30 + frac;
    int by = up ? 90 - frac : 90 + frac;
    kso_rect(c, bx - 2, by - 6, 7, 5, true);
    kso_px(c, bx, by - 7, true);
    kso_px(c, bx - 1, by, true);
    kso_px(c, bx + 3, by, true);

    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text_centered(c, 32, 3, "JUNCTION", true);

    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 116, "SPD", true);
    mc_draw_u32(c, 20, 116, s->wpm);
    kso_draw_text(c, 38, 116, "LP", true);
    mc_draw_u32(c, 50, 116, lap % 100u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) mc_left(c, s);
    else mc_right(c, s);
}
