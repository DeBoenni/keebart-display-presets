// Animation: always
/*
 * PoC 319 — "Dodecahedron" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. The dodecahedron — 20 vertices, 30 edges,
 * 12 pentagonal faces — turns from now_ms alone through the 32-step sine
 * table, with cos(p) read as sin(p + 8) and a perspective divide guarded
 * against a zero depth, so one snapshot paints one frame. Vertices are the
 * cube corners plus the three golden-ratio groups, scaled by 16
 * (phi = 26/16, 1/phi = 10/16).
 *
 * Left:  the solid itself, drifting two table steps per 100 ms frame with a
 *        wandering tilt, twenty vertex dots over thirty edges, and a
 *        Bayer-dithered ghost wireframe one frame behind.
 * Right: one pentagonal face face-on — the pentagon plus its pentagram
 *        diagonals — turning slowly in 2D, with a FACES readout.
 *
 * Motion: spin quantized to 100 ms. Hero event: every 4000 ms the solid
 * performs an eased 90-degree yaw snap — a 100 ms counter-rotation wind-up
 * (anticipation, -1 step), then an ease-out sweep of +8 steps over 400 ms,
 * held until the next cycle (cumulative snaps keep the wrap seamless).
 * Support: the pentagon face + telemetry (exact). Texture: ghost wireframe
 * one 100 ms frame behind (follow-through softening the 10 fps steps).
 * All timings are multiples of 100 ms; one "wow" per 4 s (restraint).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define DOD_FOCAL 340
#define DOD_FOV   360
#define DOD_CX    32
#define DOD_CY    62

/* (±1,±1,±1), (0,±1/phi,±phi), (±1/phi,±phi,0), (±phi,0,±1/phi) x16. */
static const int16_t DOD_V[20][3] = {
    {16, 16, 16}, {16, 16, -16}, {16, -16, 16}, {16, -16, -16},
    {-16, 16, 16}, {-16, 16, -16}, {-16, -16, 16}, {-16, -16, -16},
    {0, 10, 26}, {0, 10, -26}, {0, -10, 26}, {0, -10, -26},
    {10, 26, 0}, {10, -26, 0}, {-10, 26, 0}, {-10, -26, 0},
    {26, 0, 10}, {26, 0, -10}, {-26, 0, 10}, {-26, 0, -10}
};
static const uint8_t DOD_E[30][2] = {
    {0, 8}, {0, 12}, {0, 16},
    {1, 9}, {1, 12}, {1, 17},
    {2, 10}, {2, 13}, {2, 16},
    {3, 11}, {3, 13}, {3, 17},
    {4, 8}, {4, 14}, {4, 18},
    {5, 9}, {5, 14}, {5, 19},
    {6, 10}, {6, 15}, {6, 18},
    {7, 11}, {7, 15}, {7, 19},
    {8, 10}, {9, 11}, {12, 14}, {13, 15}, {16, 17}, {18, 19}
};

/* One pentagonal face, face-on, circumradius 30 (exact integer vertices). */
static const int16_t PEN_V[5][2] = {
    {0, 30}, {-29, 9}, {-18, -24}, {18, -24}, {29, 9}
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

/* Perspective divide with a depth floor so a vertex at or behind the eye
 * cannot divide by zero or fling a coordinate off the canvas. */
static void project(int x, int y, int z, int cx, int cy, int focal, int *px, int *py) {
    int d = z + DOD_FOV;
    if (d < DOD_FOV / 2) d = DOD_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
}

/* Tilt wanders over 3 to 5 of 32 steps on a 48 s cycle. */
static uint32_t tilt_of(uint32_t t) {
    int w = kso_sin32(t / 1500u);
    return (uint32_t)(4 + w / 64);
}

/* Yaw: 2 table steps per 100 ms frame, plus an eased 90-degree snap every
 * 4000 ms — 100 ms counter-rotation wind-up (anticipation), then an
 * ease-out sweep of +8 steps over 400 ms, held until the next cycle.
 * Cumulative snaps keep the cycle wrap seamless. */
static uint32_t snap_phase(uint32_t now) {
    uint32_t base = (now / 100u) * 2u;
    uint32_t cycle = now % 4000u;
    uint32_t snaps = now / 4000u;
    int extra;
    if (cycle < 100u) extra = -1;
    else if (cycle < 500u) extra = kmo_ease_out(cycle - 100u, 400u) * 8 / 1000;
    else extra = 8;
    return (uint32_t)((int)base + (int)(snaps * 8u) + extra);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int px[20], py[20], gx[20], gy[20];
    uint32_t yaw = snap_phase(s->now_ms);
    uint32_t tilt = tilt_of(s->now_ms);
    int i;

    kso_draw_text_centered(c, 32, 1, "DODECA", true);

    /* Follow-through: ghost wireframe one 100 ms frame behind, dithered. */
    uint32_t gyaw = snap_phase(s->now_ms - 100u);
    for (i = 0; i < 20; i++) {
        int rx, ry, rz;
        rot_xy(DOD_V[i][0], DOD_V[i][1], DOD_V[i][2], tilt, gyaw, &rx, &ry, &rz);
        project(rx, ry, rz, DOD_CX, DOD_CY, DOD_FOCAL, &gx[i], &gy[i]);
    }
    for (i = 0; i < 30; i++) {
        kmo_line_d(c, gx[DOD_E[i][0]], gy[DOD_E[i][0]],
                      gx[DOD_E[i][1]], gy[DOD_E[i][1]], 4);
    }

    for (i = 0; i < 20; i++) {
        int rx, ry, rz;
        rot_xy(DOD_V[i][0], DOD_V[i][1], DOD_V[i][2], tilt, yaw, &rx, &ry, &rz);
        project(rx, ry, rz, DOD_CX, DOD_CY, DOD_FOCAL, &px[i], &py[i]);
    }
    for (i = 0; i < 30; i++) {
        kso_line(c, px[DOD_E[i][0]], py[DOD_E[i][0]],
                    px[DOD_E[i][1]], py[DOD_E[i][1]], true);
    }
    for (i = 0; i < 20; i++) kso_fill_circle(c, px[i], py[i], 1, true);

    kso_draw_text_centered(c, 32, 118, "20V / 30E", true);
}

/* Face-on pentagon turning in 2D: rotate by phase p, screen y flipped. */
static void pen_point(int i, uint32_t p, int *px, int *py) {
    int s = kso_sin32(p), co = kso_sin32(p + 8u);
    int x = PEN_V[i][0], y = PEN_V[i][1];
    *px = 32 + (x * co - y * s) / 127;
    *py = 62 - (x * s + y * co) / 127;
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int px[5], py[5], gx[5], gy[5];
    uint32_t p = s->now_ms / 150u;                   /* slow face turn */
    int i;

    kso_draw_text_centered(c, 32, 1, "PENTAGON", true);

    /* Follow-through: ghost pentagon one frame behind, dithered. */
    uint32_t gp = (s->now_ms - 100u) / 150u;
    for (i = 0; i < 5; i++) pen_point(i, gp, &gx[i], &gy[i]);
    for (i = 0; i < 5; i++) {
        kmo_line_d(c, gx[i], gy[i], gx[(i + 1) % 5], gy[(i + 1) % 5], 4);
    }

    for (i = 0; i < 5; i++) pen_point(i, p, &px[i], &py[i]);
    for (i = 0; i < 5; i++) {
        kso_line(c, px[i], py[i], px[(i + 1) % 5], py[(i + 1) % 5], true);
    }
    /* pentagram diagonals, demoted to dithered texture */
    for (i = 0; i < 5; i++) {
        kmo_line_d(c, px[i], py[i], px[(i + 2) % 5], py[(i + 2) % 5], 8);
    }
    for (i = 0; i < 5; i++) kso_fill_circle(c, px[i], py[i], 1, true);

    kso_draw_text_centered(c, 32, 118, "12 FACES", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
