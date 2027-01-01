// Animation: always
/*
 * PoC 322 — "Gyroscope" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Three nested gimbal rings — radii 40,
 * 30, 20 — each turning on its own pair of axes from now_ms alone through
 * the 32-step sine table, with cos(p) read as sin(p + 8) and a perspective
 * divide guarded against a zero depth, so one snapshot paints one frame.
 *
 * Left:  all three rings — the outer ring nearly face-on and yawing slow,
 *        the middle ring pitched by the precession clock, the inner rotor
 *        tumbling fast — plus a centre dot and a dithered ghost of the
 *        inner rotor one frame behind.
 * Right: one large precession ring with a bead riding it, a ticked vertical
 *        axis whose marker follows the precession angle, and a PREC degree
 *        readout.
 *
 * Motion: all clocks quantized to 100 ms. Hero event: every 6000 ms the
 * middle ring performs an eased 90-degree precession snap — a 100 ms
 * counter-rotation wind-up (anticipation, -1 step), then an ease-out sweep
 * of +8 steps over 400 ms, held until the next cycle (cumulative snaps keep
 * the wrap seamless). Support: precession ring + axis + PREC telemetry
 * (exact). Texture: ghost of the fastest element (the inner rotor, and the
 * bead on the right) one 100 ms frame behind — follow-through belongs to
 * whatever moves fastest. One "wow" per 6 s (restraint).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define GYR_FOCAL 250
#define GYR_FOV   440
#define GYR_CX    32
#define GYR_CY    62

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
    int d = z + GYR_FOV;
    if (d < GYR_FOV / 2) d = GYR_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
}

/* One ring of radius r, local circle in the xy-plane, oriented by
 * rot_xy(phx, phy): 16 points around, closed polyline. Level 16 = solid. */
static void draw_ring(kso_canvas_t *c, int r, uint32_t phx, uint32_t phy,
                      int cx, int focal, int level) {
    int fx = 0, fy = 0, px = 0, py = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t q = (uint32_t)i * 2u;
        int lx = r * kso_sin32(q + 8u) / 127;
        int ly = r * kso_sin32(q) / 127;
        int rx, ry, rz, cx0, cy0;
        rot_xy(lx, ly, 0, phx, phy, &rx, &ry, &rz);
        project(rx, ry, rz, cx, GYR_CY, focal, &cx0, &cy0);
        if (i == 0) { fx = cx0; fy = cy0; }
        else kmo_line_d(c, px, py, cx0, cy0, level);
        px = cx0; py = cy0;
    }
    kmo_line_d(c, px, py, fx, fy, level);
}

/* Precession phase: slow drift plus an eased 90-degree snap every 6000 ms —
 * 100 ms counter-rotation wind-up (anticipation), then an ease-out sweep
 * of +8 steps over 400 ms, held until the next cycle. */
static uint32_t precess_phase(uint32_t now) {
    uint32_t base = now / 500u;
    uint32_t cycle = now % 6000u;
    uint32_t snaps = now / 6000u;
    int extra;
    if (cycle < 100u) extra = -1;
    else if (cycle < 500u) extra = kmo_ease_out(cycle - 100u, 400u) * 8 / 1000;
    else extra = 8;
    return (uint32_t)((int)base + (int)(snaps * 8u) + extra);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t precess = precess_phase(now);

    kso_draw_text_centered(c, 32, 1, "GYROSCOPE", true);

    /* Follow-through: ghost of the fastest element (inner rotor) one
     * 100 ms frame behind, dithered. */
    draw_ring(c, 20, (now - 100u) / 150u, (now - 100u) / 100u, GYR_CX, GYR_FOCAL, 4);

    draw_ring(c, 40, 2u, now / 400u, GYR_CX, GYR_FOCAL, 16);            /* outer */
    draw_ring(c, 30, precess, 6u + now / 600u, GYR_CX, GYR_FOCAL, 16);  /* middle */
    draw_ring(c, 20, now / 150u, now / 100u, GYR_CX, GYR_FOCAL, 16);     /* rotor */
    kso_fill_circle(c, GYR_CX, GYR_CY, 1, true);

    kso_draw_text_centered(c, 32, 118, "3 RINGS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t precess = precess_phase(now);
    uint32_t phy = now / 500u;
    uint32_t deg = (precess % 32u) * 45u / 4u;       /* 0 to 348, 32 steps */
    int cx = 26;                                     /* clear of the axis */

    kso_draw_text_centered(c, 30, 1, "PRECESSION", true);

    /* ticked vertical axis: the marker rides it with the precession angle */
    kso_vline(c, 53, 18, 87, true);
    for (int y = 18; y <= 104; y += 11) kso_hline(c, 51, y, 3, true);
    int mark = 18 + (int)(deg * 86u / 360u);
    kso_fill_rect(c, 52, mark, 3, 3, true);

    /* Follow-through: ghost ring + ghost bead one frame behind, dithered. */
    uint32_t gprecess = precess_phase(now - 100u);
    uint32_t gphy = (now - 100u) / 500u;
    draw_ring(c, 42, gprecess, gphy, cx, GYR_FOCAL, 4);

    draw_ring(c, 42, precess, phy, cx, GYR_FOCAL, 16);

    /* bead riding the ring, plus its dithered ghost */
    uint32_t qb = now / 80u;
    int lx = 42 * kso_sin32(qb + 8u) / 127;
    int ly = 42 * kso_sin32(qb) / 127;
    int rx, ry, rz, px, py;
    rot_xy(lx, ly, 0, precess, phy, &rx, &ry, &rz);
    project(rx, ry, rz, cx, GYR_CY, GYR_FOCAL, &px, &py);
    kso_fill_circle(c, px, py, 2, true);

    uint32_t gqb = (now - 100u) / 80u;
    int glx = 42 * kso_sin32(gqb + 8u) / 127;
    int gly = 42 * kso_sin32(gqb) / 127;
    int gpx, gpy;
    rot_xy(glx, gly, 0, gprecess, gphy, &rx, &ry, &rz);
    project(rx, ry, rz, cx, GYR_CY, GYR_FOCAL, &gpx, &gpy);
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy <= 4) kmo_dither_px(c, gpx + dx, gpy + dy, 6);
        }
    }

    kso_draw_text(c, 5, 114, "PREC", true);
    char buf[4];
    buf[0] = (char)('0' + (int)((deg / 100u) % 10u));
    buf[1] = (char)('0' + (int)((deg / 10u) % 10u));
    buf[2] = (char)('0' + (int)(deg % 10u));
    buf[3] = '\0';
    kso_draw_text(c, 34, 114, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
