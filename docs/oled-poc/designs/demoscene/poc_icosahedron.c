// Animation: always
/*
 * PoC 318 — "Icosahedron" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. The icosahedron — 12 vertices sitting on
 * three golden rectangles, 30 edges — turns from now_ms alone through the
 * 32-step sine table, with cos(p) read as sin(p + 8) and a perspective
 * divide guarded against a zero depth, so one snapshot paints one frame.
 *
 * Left:  the solid itself, yaw spinning one table step per 100 ms frame
 *        while the tilt wanders between 3 and 5 steps, twelve vertex dots
 *        over thirty edges, and a Bayer-dithered ghost wireframe one frame
 *        behind.
 * Right: the three golden rectangles that construct the solid, turning on
 *        a slower counter-clock, plus a SPIN degree readout.
 *
 * Motion: spin clocks quantized to 100 ms (one phase step per frame). Hero:
 * the turning solid. Support: the golden-rectangle construction + SPIN
 * telemetry (exact). Texture: ghost wireframe one 100 ms frame behind
 * (follow-through that softens the steppy 10 fps rotation).
 * Anticipation + follow-through: every 8000 ms a zoom heartbeat — 100 ms
 * pull-in (focal -8, wind-up), an ease-out-back bloom (overshoot past +8),
 * then an ease-out settle over 300 ms. One "wow" per 8 s (restraint).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define ICO_FOCAL 300
#define ICO_FOV   380
#define ICO_CX    32
#define ICO_CY    62

/* (0,±1,±phi), (±1,±phi,0), (±phi,0,±1) scaled by 16 (phi = 26/16 = 1.625). */
static const int16_t ICO_V[12][3] = {
    {0, 16, 26}, {0, 16, -26}, {0, -16, 26}, {0, -16, -26},
    {16, 26, 0}, {16, -26, 0}, {-16, 26, 0}, {-16, -26, 0},
    {26, 0, 16}, {26, 0, -16}, {-26, 0, 16}, {-26, 0, -16}
};
static const uint8_t ICO_E[30][2] = {
    {0, 2}, {0, 4}, {0, 6}, {0, 8}, {0, 10},
    {1, 3}, {1, 4}, {1, 6}, {1, 9}, {1, 11},
    {2, 5}, {2, 7}, {2, 8}, {2, 10},
    {3, 5}, {3, 7}, {3, 9}, {3, 11},
    {4, 6}, {4, 8}, {4, 9},
    {5, 7}, {5, 8}, {5, 9},
    {6, 10}, {6, 11},
    {7, 10}, {7, 11},
    {8, 9},
    {10, 11}
};
/* The three golden rectangles as corner cycles into ICO_V. */
static const uint8_t ICO_R[3][4] = {
    {0, 1, 3, 2}, {4, 6, 7, 5}, {8, 9, 11, 10}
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
    int d = z + ICO_FOV;
    if (d < ICO_FOV / 2) d = ICO_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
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
    int px[12], py[12], gx[12], gy[12];
    uint32_t yaw = s->now_ms / 100u;                 /* quantized spin */
    uint32_t tilt = tilt_of(s->now_ms);
    int focal = ICO_FOCAL + zoom_pop(s->now_ms);
    int i;

    kso_draw_text_centered(c, 32, 1, "ICOSA", true);

    /* Follow-through: ghost wireframe one 100 ms frame behind, dithered. */
    uint32_t gyaw = (s->now_ms - 100u) / 100u;
    for (i = 0; i < 12; i++) {
        int rx, ry, rz;
        rot_xy(ICO_V[i][0], ICO_V[i][1], ICO_V[i][2], tilt, gyaw, &rx, &ry, &rz);
        project(rx, ry, rz, ICO_CX, ICO_CY, focal, &gx[i], &gy[i]);
    }
    for (i = 0; i < 30; i++) {
        kmo_line_d(c, gx[ICO_E[i][0]], gy[ICO_E[i][0]],
                      gx[ICO_E[i][1]], gy[ICO_E[i][1]], 4);
    }

    for (i = 0; i < 12; i++) {
        int rx, ry, rz;
        rot_xy(ICO_V[i][0], ICO_V[i][1], ICO_V[i][2], tilt, yaw, &rx, &ry, &rz);
        project(rx, ry, rz, ICO_CX, ICO_CY, focal, &px[i], &py[i]);
    }
    for (i = 0; i < 30; i++) {
        kso_line(c, px[ICO_E[i][0]], py[ICO_E[i][0]],
                    px[ICO_E[i][1]], py[ICO_E[i][1]], true);
    }
    /* dots last, so a vertex stays legible where several edges meet */
    for (i = 0; i < 12; i++) kso_fill_circle(c, px[i], py[i], 1, true);

    kso_draw_text_centered(c, 32, 118, "12V / 30E", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int px[12], py[12], gx[12], gy[12];
    uint32_t spin = s->now_ms / 250u;                /* slower counter-clock */
    uint32_t tilt = (uint32_t)(4 + kso_sin32(s->now_ms / 2000u) / 64);
    uint32_t deg = (spin % 32u) * 45u / 4u;          /* 0 to 348, 32 steps */
    int focal = ICO_FOCAL + zoom_pop(s->now_ms);
    int i, r;

    kso_draw_text_centered(c, 32, 1, "GOLD RECTS", true);

    /* Follow-through: ghost rectangles one frame behind, dithered. */
    uint32_t gspin = (s->now_ms - 100u) / 250u;
    for (i = 0; i < 12; i++) {
        int rx, ry, rz;
        rot_xy(ICO_V[i][0], ICO_V[i][1], ICO_V[i][2], tilt, gspin, &rx, &ry, &rz);
        project(rx, ry, rz, ICO_CX, ICO_CY, focal, &gx[i], &gy[i]);
    }
    for (r = 0; r < 3; r++) {
        for (i = 0; i < 4; i++) {
            int a = ICO_R[r][i], b = ICO_R[r][(i + 1) & 3];
            kmo_line_d(c, gx[a], gy[a], gx[b], gy[b], 4);
        }
    }

    for (i = 0; i < 12; i++) {
        int rx, ry, rz;
        rot_xy(ICO_V[i][0], ICO_V[i][1], ICO_V[i][2], tilt, spin, &rx, &ry, &rz);
        project(rx, ry, rz, ICO_CX, ICO_CY, focal, &px[i], &py[i]);
    }
    for (r = 0; r < 3; r++) {
        for (i = 0; i < 4; i++) {
            int a = ICO_R[r][i], b = ICO_R[r][(i + 1) & 3];
            kso_line(c, px[a], py[a], px[b], py[b], true);
        }
    }
    for (i = 0; i < 12; i++) kso_fill_circle(c, px[i], py[i], 1, true);

    kso_draw_text(c, 8, 114, "SPIN", true);
    char buf[4];
    buf[0] = (char)('0' + (int)((deg / 100u) % 10u));
    buf[1] = (char)('0' + (int)((deg / 10u) % 10u));
    buf[2] = (char)('0' + (int)(deg % 10u));
    buf[3] = '\0';
    kso_draw_text(c, 38, 114, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
