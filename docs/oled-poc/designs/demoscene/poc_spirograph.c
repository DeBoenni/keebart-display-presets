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
 *
 * Motion: rotation quantized to 100ms frames (2 deg/frame). Hero: the petal
 * bloom — every 4000ms each petal contracts 10% (anticipation hang at the
 * bottom of the cycle) then swells to 110% on an ease-in-out curve, with a
 * 100ms-per-petal stagger capped at 400ms; petal radii also grow smoothly
 * (ease-in-out over 3000ms) instead of stepping. Support: each petal drags
 * a Bayer-dithered ghost arc one frame behind (follow-through, level 5).
 * Right panel micro-interaction: the newest set pip fills with ease-out
 * over 200ms. All timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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

/* Integer arc: polyline approximation of circle arc a0..a1 around (cx,cy).
 * level 16 = solid; lower = Bayer-dithered ghost arc. */
static void draw_arc(kso_canvas_t *c, int cx, int cy, int r, uint32_t a0, uint32_t a1,
                     int level) {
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
        if (level >= 16) kso_line(c, px, py, x, y, true);
        else kmo_line_d(c, px, py, x, y, level);
        px = x;
        py = y;
    }
}

/* Per-petal bloom factor (900..1100 per-mille) on a 4000ms cycle with a
 * 100ms stagger per petal (capped at 400ms). The cycle hangs contracted
 * at 900 (anticipation) before swelling eased to 1100 and back. */
static int petal_bloom(uint32_t now, uint32_t i) {
    int t = (int)(now % 4000u) - (int)(i % 5u) * 100;
    if (t < 0) t += 4000;
    int tri = t < 2000 ? t : 4000 - t;
    return 900 + (int)kmo_ease_in_out_long((uint32_t)tri, 2000u) * 200 / 1000;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 58;
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t rot = ((now / 100u) * 2u) % 360u;
    uint32_t rot_lag = ((lag / 100u) * 2u) % 360u;
    /* Petal radii grow smoothly (ease-in-out over 3000ms) instead of
     * stepping through 5 discrete sizes. */
    int grow = (int)kmo_ease_in_out_long(now % 3000u, 3000u) * 12 / 1000;
    for (uint32_t i = 0; i < 8u; i++) {
        int r = (7 + grow + (int)(i % 3u) * 2) * petal_bloom(now, i) / 1000;
        uint32_t a0 = rot + i * 45u;
        /* Follow-through: dithered ghost petal one frame behind. */
        draw_arc(c, cx, cy, r, rot_lag + i * 45u, rot_lag + i * 45u + 90u, 5);
        draw_arc(c, cx, cy, r, a0, a0 + 90u, 16);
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
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t rot = 360u - ((now / 100u) * 2u) % 360u;    /* opposite spin */
    uint32_t rot_lag = 360u - ((lag / 100u) * 2u) % 360u;
    uint32_t set = (now / 700u) % 10u;           /* wheel step 0..9 */
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t a = rot + i * 60u;
        int ax = cx + 13 * cos_d(a) / 127;
        int ay = cy + 13 * sin_d(a) / 127;
        int r = 7 + (int)(i % 3u) * 2;                /* 7..11 */
        /* Follow-through: dithered ghost arc one frame behind. */
        uint32_t al = rot_lag + i * 60u;
        draw_arc(c, cx + 13 * cos_d(al) / 127, cy + 13 * sin_d(al) / 127,
                 r, al + 90u, al + 210u, 5);
        draw_arc(c, ax, ay, r, a + 90u, a + 210u, 16); /* 120-degree arcs */
    }
    kso_fill_circle(c, cx, cy, 3, true);
    /* step pips: filled up to the current set; the newest pip fills with
     * ease-out over 200ms (micro-interaction) instead of popping. */
    uint32_t t = now % 700u;
    if (t > 200u) t = 200u;
    for (uint32_t i = 0; i < 10u; i++) {
        if (i < set) {
            kso_fill_rect(c, 7 + (int)i * 5, 104, 4, 4, true);
        } else if (i == set) {
            int h = 1 + (int)kmo_ease_out(t, 200u) * 3 / 1000;
            kso_fill_rect(c, 7 + (int)i * 5, 108 - h, 4, h, true);
        } else {
            kso_rect(c, 7 + (int)i * 5, 104, 4, 4, true);
        }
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
