// Animation: always
/*
 * PoC 16 — "Wireframe" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. Two platonic solids tumbling on an integer-only 3D pipeline
 * after TurtleAnimations projections/transform.py: rotate around X then Y
 * with the 32-step sine table, then a perspective divide by a clamped depth.
 * Angles come from now_ms, so frames are pure functions of (state, now_ms).
 *
 * Left:  octahedron wireframe — 6 vertices, 12 edges, tumbling with
 *        different X and Y angular speeds, dot on every vertex.
 * Right: tetrahedron wireframe — 4 vertices, 6 edges, vertex dots, a spin
 *        hand and a "SPIN nnn" degree readout.
 *
 * Motion: tumble phases quantized to 100ms frames (linear is reserved for
 * the continuous spin per MOTION_SPEC). Hero event: every 4000ms the solid
 * performs an eased 90-degree yaw snap (kmo_ease_out over 400ms) with a
 * 100ms counter-rotation wind-up (anticipation) on the frame before each
 * snap. Support: during the snap a Bayer-dithered ghost of the pose from
 * 100ms ago (kmo_line_d level 6) settles behind the edges (follow-through),
 * and the right-panel spin hand drags a dithered ghost hand one frame
 * behind. Texture: the steady tumble itself. All timings are multiples of
 * 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define WF_FOCAL 250
#define WF_FOV   440

static const int8_t OCTA_V[6][3] = {
    {30, 0, 0}, {-30, 0, 0}, {0, 40, 0}, {0, -40, 0}, {0, 0, 30}, {0, 0, -30}
};
static const uint8_t OCTA_E[12][2] = {
    {0,2}, {0,3}, {0,4}, {0,5}, {1,2}, {1,3},
    {1,4}, {1,5}, {2,4}, {2,5}, {3,4}, {3,5}
};
static const int8_t TETRA_V[4][3] = {
    {26, 26, 26}, {26, -26, -26}, {-26, 26, -26}, {-26, -26, 26}
};
static const uint8_t TETRA_E[6][2] = {
    {0,1}, {0,2}, {0,3}, {1,2}, {1,3}, {2,3}
};

/* Rotate (x,y,z) around X by phx, then around Y by phy (32 phase = one turn). */
static void rot3(int x, int y, int z, uint32_t phx, uint32_t phy,
                 int *ox, int *oy, int *oz) {
    int sa = kso_sin32(phx), ca = kso_sin32(phx + 8u);
    int sb = kso_sin32(phy), cb = kso_sin32(phy + 8u);
    int y1 = (y * ca - z * sa) / 127;
    int z1 = (y * sa + z * ca) / 127;
    *ox = (x * cb + z1 * sb) / 127;
    *oy = y1;
    *oz = (z1 * cb - x * sb) / 127;
}

/* Perspective divide: screen = center + coord * focal / (z + fov). */
static void proj3(int x, int y, int z, int cx, int cy, int *px, int *py) {
    int d = z + WF_FOV;
    if (d < 24) d = 24;
    *px = cx + (x * WF_FOCAL) / d;
    *py = cy - (y * WF_FOCAL) / d;
}

/* Quantized tumble phase (steps per 100ms frame = num/den) with a periodic
 * eased 90-degree snap every 4000ms. Profile within each cycle, sampled at
 * 100ms frames: 0 -> -1 (anticipation wind-up) -> +8 eased (snap) -> hold.
 * Cumulative snaps keep the cycle wrap seamless. */
static uint32_t wf_phase(uint32_t now, uint32_t num, uint32_t den) {
    uint32_t base = (now / 100u) * num / den;
    uint32_t cycle = now % 4000u;
    uint32_t snaps = now / 4000u;
    int extra;
    if (cycle < 100u) {
        extra = -(int)(kmo_ease_out(cycle, 100u) / 1000u);
    } else if (cycle < 500u) {
        extra = -1 + (int)(kmo_ease_out(cycle - 100u, 400u) * 9u / 1000u);
    } else {
        extra = 8;
    }
    return (uint32_t)((int)(base + snaps * 8u) + extra);
}

/* level 16 = solid edges; lower = Bayer-dithered ghost pose. */
static void draw_shape(kso_canvas_t *c, const int8_t (*v)[3], int nv,
                       const uint8_t (*e)[2], int ne,
                       uint32_t phx, uint32_t phy, int cx, int cy,
                       bool dots, int level) {
    int px[8], py[8];
    for (int i = 0; i < nv; i++) {
        int rx, ry, rz;
        rot3(v[i][0], v[i][1], v[i][2], phx, phy, &rx, &ry, &rz);
        proj3(rx, ry, rz, cx, cy, &px[i], &py[i]);
    }
    for (int i = 0; i < ne; i++) {
        if (level >= 16) {
            kso_line(c, px[e[i][0]], py[e[i][0]], px[e[i][1]], py[e[i][1]], true);
        } else {
            kmo_line_d(c, px[e[i][0]], py[e[i][0]], px[e[i][1]], py[e[i][1]], level);
        }
    }
    if (dots && level >= 16) {
        for (int i = 0; i < nv; i++) kso_fill_circle(c, px[i], py[i], 1, true);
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
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t phx = wf_phase(now, 3u, 2u);   /* 1.5 steps per frame */
    uint32_t phy = wf_phase(now, 2u, 1u);   /* 2 steps per frame */
    kso_draw_text_centered(c, 32, 2, "OCTA", true);
    /* Follow-through: during the snap, a dithered ghost of the pose from
     * 100ms ago settles behind the hero edges. */
    uint32_t cycle = now % 4000u;
    if (cycle >= 100u && cycle < 600u) {
        draw_shape(c, OCTA_V, 6, OCTA_E, 12,
                   wf_phase(lag, 3u, 2u), wf_phase(lag, 2u, 1u),
                   32, 66, false, 6);
    }
    draw_shape(c, OCTA_V, 6, OCTA_E, 12, phx, phy, 32, 66, true, 16);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t phx = wf_phase(now, 2u, 1u);
    uint32_t phy = wf_phase(now, 1u, 1u);
    uint32_t deg = (phx % 32u) * 45u / 4u;      /* spin degrees, 0..348 */
    uint32_t a = phx % 32u;                     /* dial phase == spin phase */
    int hx = 32 + kso_sin32(a) * 10 / 127;
    int hy = 24 - kso_sin32(a + 8u) * 10 / 127;

    kso_draw_text_centered(c, 32, 2, "TETRA", true);
    kso_fill_circle(c, 32, 24, 1, true);
    /* Support: dithered ghost hand one frame behind the hero hand. */
    uint32_t al = wf_phase(lag, 2u, 1u) % 32u;
    kmo_line_d(c, 32, 24, 32 + kso_sin32(al) * 10 / 127,
               24 - kso_sin32(al + 8u) * 10 / 127, 8);
    kso_line(c, 32, 24, hx, hy, true);
    /* Follow-through: dithered ghost pose during the snap window. */
    uint32_t cycle = now % 4000u;
    if (cycle >= 100u && cycle < 600u) {
        draw_shape(c, TETRA_V, 4, TETRA_E, 6,
                   wf_phase(lag, 2u, 1u), wf_phase(lag, 1u, 1u), 32, 76, false, 6);
    }
    draw_shape(c, TETRA_V, 4, TETRA_E, 6, phx, phy, 32, 76, true, 16);
    kso_draw_text(c, 2, 116, "SPIN", true);
    draw_u32(c, 32, 116, deg);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
