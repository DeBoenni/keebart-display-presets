// Animation: always
/*
 * PoC 59 — "Star Tetrahedron" (OLED 64x128, Sofle Choc Pro).
 *
 * Two interpenetrating tetrahedra (merkaba) spinning as an integer 3D
 * wireframe, inspired by legacy/star_tetrahedron.py in
 * AaricaMatrix/TurtleAnimations: 8 vertices, 12 edges, yaw + pitch
 * rotation via kso_sin32 phases and a clamped perspective divide. All
 * timing comes from now_ms, so frames are deterministic.
 *
 * Left:  both tetrahedra — 12 edges plus 8 vertex dots — with a yaw readout.
 * Right: one tetrahedron alone, chunkier vertex dots, spin label, edge count.
 */
#include "oled_canvas.h"

/* Up tetrahedron and its negation (down tetrahedron), world units. */
static const int8_t TET_V[8][3] = {
    {0, 39, 0}, {48, -13, 0}, {-24, -13, 42}, {-24, -13, -42},
    {0, -39, 0}, {-48, 13, 0}, {24, 13, -42}, {24, 13, 42}
};
/* Complete graph K4 per tetrahedron: 6 + 6 edges. */
static const uint8_t TET_E[12][2] = {
    {0, 1}, {0, 2}, {0, 3}, {1, 2}, {1, 3}, {2, 3},
    {4, 5}, {4, 6}, {4, 7}, {5, 6}, {5, 7}, {6, 7}
};

/* Yaw about vertical, tilt about horizontal, perspective divide. */
static void proj(const int8_t *v, uint32_t yaw, uint32_t tilt, int *ox, int *oy) {
    int sy = kso_sin32(yaw), cy = kso_sin32(yaw + 8u);
    int st = kso_sin32(tilt), ct = kso_sin32(tilt + 8u);
    int x1 = (v[0] * cy - v[2] * sy) / 127;
    int z1 = (v[0] * sy + v[2] * cy) / 127;
    int y1 = (v[1] * ct - z1 * st) / 127;
    int z2 = (v[1] * st + z1 * ct) / 127;
    int f = 210 - z2;
    if (f < 110) f = 110;
    *ox = 32 + x1 * 44 / f;
    *oy = 62 + y1 * 44 / f;
}

static void fmt3(char *buf, unsigned v) {
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t yaw = (s->now_ms / 60u) & 31u;                        /* ~1.9 s/turn */
    uint32_t tilt = 5u + (uint32_t)(kso_sin32(s->now_ms / 800u) / 64); /* 4..6 steps */
    int vx[8], vy[8];
    for (int i = 0; i < 8; i++) proj(TET_V[i], yaw, tilt, &vx[i], &vy[i]);
    for (int e = 0; e < 12; e++) {
        int a = TET_E[e][0], b = TET_E[e][1];
        kso_line(c, vx[a], vy[a], vx[b], vy[b], true);
    }
    for (int i = 0; i < 8; i++) kso_fill_circle(c, vx[i], vy[i], 2, true);
    kso_draw_text_centered(c, 32, 2, "MERKABA", true);
    char b[4];
    fmt3(b, yaw * 45u / 4u);                                        /* steps -> deg */
    kso_draw_text(c, 8, 118, "AY", true);
    kso_draw_text(c, 26, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t yaw = (s->now_ms / 60u) & 31u;
    uint32_t tilt = 5u + (uint32_t)(kso_sin32(s->now_ms / 800u + 3u) / 64);
    int vx[4], vy[4];
    for (int i = 0; i < 4; i++) proj(TET_V[i], yaw, tilt, &vx[i], &vy[i]);
    for (int e = 0; e < 6; e++) {                                   /* one tetra only */
        int a = TET_E[e][0], b = TET_E[e][1];
        kso_line(c, vx[a], vy[a], vx[b], vy[b], true);
    }
    for (int i = 0; i < 4; i++) kso_fill_circle(c, vx[i], vy[i], 3, true);
    kso_draw_text_centered(c, 32, 2, "TETRA", true);
    char b[4];
    fmt3(b, yaw * 45u / 4u);
    kso_draw_text(c, 4, 108, "SPIN", true);
    kso_draw_text(c, 34, 108, b, true);
    kso_draw_text_centered(c, 32, 118, "E 06", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
