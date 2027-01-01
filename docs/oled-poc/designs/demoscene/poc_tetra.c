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
 *
 * Motion: yaw quantized to 100ms frames (2 steps/frame). Hero event: every
 * 4000ms the merkaba performs an eased 90-degree yaw snap — a 100ms
 * counter-rotation wind-up (anticipation) then an ease-out sweep
 * (kmo_ease_out over 400ms), held until the next cycle. Support: during
 * the snap a Bayer-dithered ghost of the pose from 100ms ago (level 6)
 * settles behind the edges (follow-through). Texture: the down-tetrahedron
 * is demoted to a dithered stroke (level 12) so the up-tetrahedron reads
 * as the single hero. All timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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

/* Quantized yaw (2 steps per 100ms frame) with an eased 90-degree snap
 * every 4000ms. Profile sampled at 100ms frames: 0 -> -1 (anticipation
 * wind-up) -> +8 eased (snap) -> hold. Cumulative snaps keep the cycle
 * wrap seamless. */
static uint32_t tet_phase(uint32_t now) {
    uint32_t base = (now / 100u) * 2u;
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

/* Draw verts [v_off, v_off+nv) and edges [e_off, e_off+ne).
 * level 16 = solid; lower = Bayer-dithered (ghost or demoted layer).
 * dot_r > 0 draws vertex dots (solid at level 16, dithered below). */
static void draw_tet(kso_canvas_t *c, uint32_t yaw, uint32_t tilt,
                     int v_off, int nv, int e_off, int ne, int level, int dot_r) {
    int vx[8], vy[8];
    for (int i = 0; i < nv; i++) proj(TET_V[v_off + i], yaw, tilt, &vx[i], &vy[i]);
    for (int e = 0; e < ne; e++) {
        int a = TET_E[e_off + e][0] - v_off, b = TET_E[e_off + e][1] - v_off;
        if (level >= 16) kso_line(c, vx[a], vy[a], vx[b], vy[b], true);
        else kmo_line_d(c, vx[a], vy[a], vx[b], vy[b], level);
    }
    if (dot_r > 0) {
        for (int i = 0; i < nv; i++) {
            if (level >= 16) kso_fill_circle(c, vx[i], vy[i], dot_r, true);
            else kmo_dither_px(c, vx[i], vy[i], level);
        }
    }
}

static void fmt3(char *buf, unsigned v) {
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t yaw = tet_phase(now) & 31u;
    uint32_t yaw_lag = tet_phase(lag) & 31u;
    uint32_t tilt = 5u + (uint32_t)(kso_sin32(now / 800u) / 64);      /* 4..6 steps */
    uint32_t tilt_lag = 5u + (uint32_t)(kso_sin32(lag / 800u) / 64);
    /* Follow-through: dithered ghost of the full pose during the snap. */
    uint32_t cycle = now % 4000u;
    if (cycle >= 100u && cycle < 600u) {
        draw_tet(c, yaw_lag, tilt_lag, 0, 8, 0, 12, 6, 0);
    }
    draw_tet(c, yaw, tilt, 0, 4, 0, 6, 16, 2);    /* up tetra: hero, solid */
    draw_tet(c, yaw, tilt, 4, 4, 6, 6, 12, 2);   /* down tetra: texture */
    kso_draw_text_centered(c, 32, 2, "MERKABA", true);
    char b[4];
    fmt3(b, yaw * 45u / 4u);                                        /* steps -> deg */
    kso_draw_text(c, 8, 118, "AY", true);
    kso_draw_text(c, 26, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t yaw = tet_phase(now) & 31u;
    uint32_t yaw_lag = tet_phase(lag) & 31u;
    uint32_t tilt = 5u + (uint32_t)(kso_sin32(now / 800u + 3u) / 64);
    uint32_t tilt_lag = 5u + (uint32_t)(kso_sin32(lag / 800u + 3u) / 64);
    uint32_t cycle = now % 4000u;
    if (cycle >= 100u && cycle < 600u) {
        draw_tet(c, yaw_lag, tilt_lag, 0, 4, 0, 6, 6, 0);
    }
    draw_tet(c, yaw, tilt, 0, 4, 0, 6, 16, 3);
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
