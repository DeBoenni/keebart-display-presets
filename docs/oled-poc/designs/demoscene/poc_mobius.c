// Animation: always
/*
 * PoC 323 — "Mobius Strip" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A parametric Mobius strip — half-twist
 * band, radius 30, half-width 12 — tumbling from now_ms alone through the
 * 32-step sine table, with cos(p) read as sin(p + 8) and a perspective
 * divide guarded against a zero depth, so one snapshot paints one frame.
 * Stations sample u over two full turns (phases 0..62, half-angle exact),
 * which traces the single boundary edge as one closed curve.
 *
 * Left:  the whole strip — boundary edge, sixteen rungs across the width
 *        showing the half-twist, a faint centre spine — with a
 *        Bayer-dithered ghost one frame behind.
 * Right: the boundary edge alone as one closed curve on its own slower
 *        clock, with a bead riding it — one edge, one side — plus a
 *        dithered ghost bead.
 *
 * Motion: spin quantized to 100 ms (one phase step per frame); tilt wanders
 * over 3 to 5 steps on a 48 s cycle. Hero: the tumbling strip. Support:
 * edge curve + riding bead (exact). Texture: centre spine (dithered) and
 * ghost strip one 100 ms frame behind (follow-through softening the 10 fps
 * steps). Anticipation + follow-through: every 8000 ms a zoom heartbeat —
 * 100 ms pull-in (focal -8, wind-up), an ease-out-back bloom (overshoot
 * past +8), then an ease-out settle over 300 ms. One "wow" per 8 s.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define MOB_R     30
#define MOB_W     12
#define MOB_FOCAL 250
#define MOB_FOV   440
#define MOB_CX    32
#define MOB_CY    62

/* Rotate around X by phx, then around Y by phy; one turn is 32 phases. */
static void rot_xy(int x, int y, int z, uint32_t phx, uint32_t phy,
                   int *ox, int *oy, int *oz) {
    int sa = kso_sin32(phx), ca = kso_sin32(phx + 8u);
    int sb = kso_sin32(phy), cb = kso_sin32(phy + 8u);
    int y1 = (y * ca - z * sa) / 127;
    int z1 = (y * sa + z * ca) / 127;
    *ox = (x * cb + z1 * sb) / 127;
    *oy = y1;
    *oz = (z1 * cb - x * sb) / 127;
}

/* Perspective divide with a depth floor so a point at or behind the eye
 * cannot divide by zero or fling a coordinate off the canvas. */
static void project(int x, int y, int z, int cx, int cy, int focal, int *px, int *py) {
    int d = z + MOB_FOV;
    if (d < MOB_FOV / 2) d = MOB_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
}

/* Strip point at station i (u = 2i phases, half-angle = i exact) and rail
 * v: ((R + v cos(u/2)) cos u, v sin(u/2), (R + v cos(u/2)) sin u), then the
 * world rotation and perspective. */
static void mob_point(int i, int v, uint32_t yaw, uint32_t tilt,
                      int cx, int focal, int *px, int *py) {
    uint32_t u = (uint32_t)i * 2u;
    uint32_t half = (uint32_t)i;
    int ch = kso_sin32(half + 8u), sh = kso_sin32(half);
    int cu = kso_sin32(u + 8u), su = kso_sin32(u);
    int rv = MOB_R + v * ch / 127;
    int x = rv * cu / 127;
    int z = rv * su / 127;
    int y = v * sh / 127;
    int rx, ry, rz;
    rot_xy(x, y, z, tilt, yaw, &rx, &ry, &rz);
    project(rx, ry, rz, cx, MOB_CY, focal, px, py);
}

/* Boundary edge (rail v = +W) over 32 stations: one closed curve, because
 * P(u + 64, v) = P(u, v) after two turns. Rungs every other station span
 * the width and make the half-twist visible. Level 16 = solid. */
static void draw_strip(kso_canvas_t *c, uint32_t yaw, uint32_t tilt,
                       int cx, int focal, int level, int rungs) {
    int fx = 0, fy = 0, px = 0, py = 0;
    for (int i = 0; i < 32; i++) {
        int cx0, cy0;
        mob_point(i, MOB_W, yaw, tilt, cx, focal, &cx0, &cy0);
        if (i == 0) { fx = cx0; fy = cy0; }
        else kmo_line_d(c, px, py, cx0, cy0, level);
        px = cx0; py = cy0;
        if (rungs && (i % 2 == 0)) {
            int ax, ay, bx, by;
            mob_point(i, -MOB_W, yaw, tilt, cx, focal, &ax, &ay);
            mob_point(i, MOB_W, yaw, tilt, cx, focal, &bx, &by);
            kmo_line_d(c, ax, ay, bx, by, level);
        }
    }
    kmo_line_d(c, px, py, fx, fy, level);
}

/* Centre spine (rail v = 0): a plain circle, one turn over 16 stations. */
static void draw_spine(kso_canvas_t *c, uint32_t yaw, uint32_t tilt,
                       int cx, int focal, int level) {
    int fx = 0, fy = 0, px = 0, py = 0;
    for (int i = 0; i < 16; i++) {
        int cx0, cy0;
        mob_point(i, 0, yaw, tilt, cx, focal, &cx0, &cy0);
        if (i == 0) { fx = cx0; fy = cy0; }
        else kmo_line_d(c, px, py, cx0, cy0, level);
        px = cx0; py = cy0;
    }
    kmo_line_d(c, px, py, fx, fy, level);
}

/* Tilt wanders over 3 to 5 of 32 steps on a 48 s cycle. */
static uint32_t tilt_of(uint32_t t) {
    int w = kso_sin32(t / 1500u);
    return (uint32_t)(4 + w / 64);
}

/* Zoom heartbeat every 8000 ms: 100 ms anticipation pull-in (-8 focal),
 * ease-out-back bloom (overshoot), ease-out settle over 300 ms. */
static int zoom_pop(uint32_t now) {
    uint32_t beat = now % 8000u;
    if (beat < 100u) return -8;
    if (beat < 400u) return -8 + 16 * kmo_ease_out_back(beat - 100u, 300u) / 1000;
    if (beat < 700u) return 8 - 8 * kmo_ease_out(beat - 400u, 300u) / 1000;
    return 0;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t yaw = s->now_ms / 100u;                 /* quantized spin */
    uint32_t tilt = tilt_of(s->now_ms);
    int focal = MOB_FOCAL + zoom_pop(s->now_ms);

    kso_draw_text_centered(c, 32, 1, "MOBIUS", true);

    /* Follow-through: ghost strip one 100 ms frame behind, dithered. */
    uint32_t gyaw = (s->now_ms - 100u) / 100u;
    draw_strip(c, gyaw, tilt, MOB_CX, focal, 4, 1);
    draw_spine(c, gyaw, tilt, MOB_CX, focal, 4);

    draw_strip(c, yaw, tilt, MOB_CX, focal, 16, 1);
    draw_spine(c, yaw, tilt, MOB_CX, focal, 8);       /* faint texture */

    kso_draw_text_centered(c, 32, 118, "HALF TWIST", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t yaw = s->now_ms / 130u;                 /* own slower clock */
    uint32_t tilt = tilt_of(s->now_ms);
    int focal = MOB_FOCAL + zoom_pop(s->now_ms);

    kso_draw_text_centered(c, 32, 1, "ONE EDGE", true);

    /* ghost edge one frame behind, dithered */
    uint32_t gyaw = (s->now_ms - 100u) / 130u;
    draw_strip(c, gyaw, tilt, MOB_CX, focal, 4, 0);

    draw_strip(c, yaw, tilt, MOB_CX, focal, 16, 0);

    /* bead riding the edge, plus its dithered ghost one station behind */
    int station = (int)((s->now_ms / 100u) % 32u);
    int px, py;
    mob_point(station, MOB_W, yaw, tilt, MOB_CX, focal, &px, &py);
    kso_fill_circle(c, px, py, 2, true);
    int gstation = (station + 31) % 32;
    int gpx, gpy;
    mob_point(gstation, MOB_W, yaw, tilt, MOB_CX, focal, &gpx, &gpy);
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy <= 4) kmo_dither_px(c, gpx + dx, gpy + dy, 6);
        }
    }

    kso_draw_text_centered(c, 32, 118, "ONE SIDE", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
