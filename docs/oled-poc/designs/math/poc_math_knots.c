// Animation: always
/*
 * PoC 924 - "Math Knots" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: every frame is a pure function of (state, now_ms). Two torus
 * knots ride the integer 3D pipeline from PoC 16: the (p,q) curve
 * x=(2+cos(qt))cos(pt), y=(2+cos(qt))sin(pt), z=sin(qt) is sampled at 64
 * points per turn with a half-step-extended 64-step sine, rotated by a fixed
 * tilt plus a yaw derived from now_ms, then perspective-projected with a
 * clamped depth divisor.
 *
 * Left:  trefoil (p=2, q=3) as a closed 64-segment polyline with a dot on
 *        every vertex, labelled "P2 Q3".
 * Right: the (p,q)=(3,4) knot with its own tilt and spin, labelled "P3 Q4"
 *        plus a yaw readout in degrees; wpm quickens the spin (param only).
 */
#include "oled_canvas.h"

#define KNOT_FOCAL 250
#define KNOT_FOV   440
#define KNOT_NSEG  64

/* Sine with 64 steps per turn in [-127, 127]: even steps read the 32-step
 * table directly, odd steps average the two neighbouring table entries. */
static int sin64(uint32_t k) {
    k &= 63u;
    if ((k & 1u) == 0u) return kso_sin32(k >> 1);
    return (kso_sin32(k >> 1) + kso_sin32((k >> 1) + 1u)) / 2;
}

/* Rotate (x,y,z) around X by phx, then around Y by phy (32 phases = one turn). */
static void knot_rot3(int x, int y, int z, uint32_t phx, uint32_t phy,
                      int *ox, int *oy, int *oz) {
    int sa = kso_sin32(phx), ca = kso_sin32(phx + 8u);
    int sb = kso_sin32(phy), cb = kso_sin32(phy + 8u);
    int y1 = (y * ca - z * sa) / 127;
    int z1 = (y * sa + z * ca) / 127;
    *ox = (x * cb + z1 * sb) / 127;
    *oy = y1;
    *oz = (z1 * cb - x * sb) / 127;
}

/* Perspective divide: screen = center + coord * focal / (z + fov), clamped. */
static void knot_proj3(int x, int y, int z, int cx, int cy, int *px, int *py) {
    int d = z + KNOT_FOV;
    if (d < 24) d = 24;
    *px = cx + (x * KNOT_FOCAL) / d;
    *py = cy - (y * KNOT_FOCAL) / d;
}

/* Sample k of the (p,q) torus knot: rotate by tilt+yaw, then project. */
static void knot_pt(int p, int q, int k, uint32_t phx, uint32_t phy,
                    int cx, int cy, int *px, int *py) {
    uint32_t t = (uint32_t)k & 63u;
    int cq = sin64(t * (uint32_t)q + 16u);   /* cos(q t) */
    int sq = sin64(t * (uint32_t)q);         /* sin(q t) */
    int cp = sin64(t * (uint32_t)p + 16u);   /* cos(p t) */
    int sp = sin64(t * (uint32_t)p);         /* sin(p t) */
    int r  = 254 + cq;                        /* (2 + cos(q t)) * 127 */
    int x  = (r * cp) / 1270;                /* scaled by 127 * 10 */
    int y  = (r * sp) / 1270;
    int z  = sq / 6;
    int rx, ry, rz;
    knot_rot3(x, y, z, phx, phy, &rx, &ry, &rz);
    knot_proj3(rx, ry, rz, cx, cy, px, py);
}

/* Closed KNOT_NSEG-segment polyline through the knot, dot on every vertex. */
static void draw_knot(kso_canvas_t *c, int p, int q, uint32_t phx, uint32_t phy,
                      int cx, int cy) {
    int ax, ay, bx, by;
    knot_pt(p, q, 0, phx, phy, cx, cy, &ax, &ay);
    for (int k = 0; k < KNOT_NSEG; k++) {
        knot_pt(p, q, k + 1, phx, phy, cx, cy, &bx, &by);
        kso_line(c, ax, ay, bx, by, true);
        kso_fill_circle(c, ax, ay, 1, true);
        ax = bx;
        ay = by;
    }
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t yaw = s->now_ms / 46u;
    kso_draw_text_centered(c, 32, 2, "TREFOIL", true);
    draw_knot(c, 2, 3, 5u, yaw, 32, 62);
    kso_draw_text_centered(c, 32, 118, "P2 Q3", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t spd = 44u - (uint32_t)s->wpm / 6u;   /* typing quickens the spin */
    if (spd < 16u) spd = 16u;
    uint32_t yaw = s->now_ms / spd;
    uint32_t deg = (yaw % 32u) * 45u / 4u;        /* yaw in degrees, 0..348 */
    kso_draw_text_centered(c, 32, 2, "TORUS KNOT", true);
    draw_knot(c, 3, 4, 7u, yaw, 32, 60);
    kso_draw_text_centered(c, 32, 108, "P3 Q4", true);
    kso_draw_text(c, 2, 118, "ROT", true);
    draw_u32(c, 32, 118, deg);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
