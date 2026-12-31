// Animation: always
/*
 * PoC 314 — "Octahedron" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Both solids turn from now_ms alone through
 * the 32-step sine table, with cos(p) read as sin(p + 8), and a perspective
 * divide guarded against a zero depth, so one snapshot always paints one frame.
 *
 * Left:  the octahedron itself. Its poles sit 54 world units from the centre,
 *        which is what makes the solid fill a portrait frame instead of a 46 px
 *        circle; yaw spins while the tilt wanders between 3 and 5 table steps
 *        so the equator is never seen edge-on. Twelve edges, then six dots.
 * Right: a square pyramid turning on one axis beside a ticked vertical axis
 *        with a marker riding it, plus a "SPIN nnn" degree readout.
 */
#include "oled_canvas.h"

#define OCT_FOCAL 340
#define OCT_FOV   340
#define OCT_CX    32
#define OCT_CY    62

static const int16_t OCT_V[6][3] = {
    {0, 54, 0}, {0, -54, 0}, {24, 0, 0}, {-24, 0, 0}, {0, 0, 24}, {0, 0, -24}
};
static const uint8_t OCT_E[12][2] = {
    {0, 2}, {0, 3}, {0, 4}, {0, 5}, {1, 2}, {1, 3},
    {1, 4}, {1, 5}, {2, 4}, {2, 5}, {3, 4}, {3, 5}
};
static const int16_t PYR_V[5][3] = {
    {0, 36, 0}, {15, -20, 15}, {15, -20, -15}, {-15, -20, -15}, {-15, -20, 15}
};
static const uint8_t PYR_E[8][2] = {
    {0, 1}, {0, 2}, {0, 3}, {0, 4}, {1, 2}, {2, 3}, {3, 4}, {4, 1}
};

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

/* Single-axis turn for the pyramid: only the yaw angle takes part. */
static void rot_y(int x, int y, int z, uint32_t ph, int *ox, int *oy, int *oz) {
    int sb = kso_sin32(ph), cb = kso_sin32(ph + 8u);
    *ox = (x * cb + z * sb) / 127;
    *oy = y;
    *oz = (z * cb - x * sb) / 127;
}

/* Perspective divide. The depth floor keeps a vertex that lands on or behind
   the eye from turning into a division by zero or a wild coordinate. */
static void project(int x, int y, int z, int cx, int cy, int *px, int *py) {
    int d = z + OCT_FOV;
    if (d < OCT_FOV / 2) d = OCT_FOV / 2;
    *px = cx + (x * OCT_FOCAL) / d;
    *py = cy - (y * OCT_FOCAL) / d;
}

/* Tilt wanders over 3 to 5 of 32 steps on a 48 s cycle: enough pitch that the
   four equator vertices always spread out, never a flat line of dots. */
static uint32_t tilt_of(uint32_t t) {
    int w = kso_sin32(t / 1500u);
    return (uint32_t)(4 + w / 64);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int px[6], py[6];
    uint32_t yaw = s->now_ms / 62u;
    uint32_t tilt = tilt_of(s->now_ms);

    kso_draw_text_centered(c, 32, 1, "OCTAHEDRON", true);

    for (int i = 0; i < 6; i++) {
        int rx, ry, rz;
        rot_xy(OCT_V[i][0], OCT_V[i][1], OCT_V[i][2], tilt, yaw, &rx, &ry, &rz);
        project(rx, ry, rz, OCT_CX, OCT_CY, &px[i], &py[i]);
    }
    for (int i = 0; i < 12; i++) {
        kso_line(c, px[OCT_E[i][0]], py[OCT_E[i][0]],
                    px[OCT_E[i][1]], py[OCT_E[i][1]], true);
    }
    /* dots last, so a vertex stays legible where several edges meet */
    for (int i = 0; i < 6; i++) kso_fill_circle(c, px[i], py[i], 1, true);

    kso_draw_text_centered(c, 32, 118, "6 V / 12 E", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int px[5], py[5];
    uint32_t spin = s->now_ms / 40u;
    uint32_t deg = (spin % 32u) * 45u / 4u;        /* 0 to 348, 32 steps */

    kso_draw_text_centered(c, 30, 1, "PYRAMID", true);

    /* ticked vertical axis: the marker rides it with the current spin */
    kso_vline(c, 53, 18, 87, true);
    for (int y = 18; y <= 104; y += 11) kso_hline(c, 51, y, 3, true);
    int mark = 18 + (int)(deg * 86u / 360u);
    kso_fill_rect(c, 52, mark, 3, 3, true);

    for (int i = 0; i < 5; i++) {
        int rx, ry, rz;
        rot_y(PYR_V[i][0], PYR_V[i][1], PYR_V[i][2], spin, &rx, &ry, &rz);
        project(rx, ry, rz, 26, 62, &px[i], &py[i]);
    }
    for (int i = 0; i < 8; i++) {
        kso_line(c, px[PYR_E[i][0]], py[PYR_E[i][0]],
                    px[PYR_E[i][1]], py[PYR_E[i][1]], true);
    }
    kso_fill_circle(c, px[0], py[0], 1, true);      /* apex marker */

    kso_draw_text(c, 5, 114, "SPIN", true);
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
