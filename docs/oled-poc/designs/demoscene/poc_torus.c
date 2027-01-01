// Animation: always
/*
 * PoC 58 — "Torus Vortex" (OLED 64x128, Sofle Choc Pro).
 *
 * Integer 3D wireframe of a torus, inspired by Torus/torus_vortex.py in
 * AaricaMatrix/TurtleAnimations: major radius R, minor radius r, grid lines
 * at u every 30 deg and v every 20 deg, rotated about yaw/pitch axes and
 * projected with a clamped perspective divide. kso_sin32 gives 32 steps per
 * turn; linear interpolation of the table gives degree resolution for the
 * grid, and all state comes from now_ms so frames are deterministic.
 *
 * Left:  full wireframe torus at steady scale, U/V grid caption.
 * Right: same torus with a breathing scale pulse, an 8-ray center star in
 *        the hole, and yaw/pitch angle readouts.
 *
 * Motion: yaw quantized to 100ms frames (2 deg/frame). Hero event: every
 * 5000ms the torus performs an eased 90-degree yaw snap — a 100ms
 * counter-rotation wind-up (anticipation, -11 deg) then an ease-out sweep
 * (kmo_ease_out over 400ms) to +90 deg, held until the next cycle.
 * Support: during the snap a Bayer-dithered ghost of the pose from 100ms
 * ago (kmo_line_d level 6) settles behind the edges (follow-through).
 * Texture: the v-rings are always drawn dithered (level 12) so the u-rings
 * read as the hero grid; the right-panel scale breathes on a slow sine.
 * All timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* Sine at degree resolution: interpolate the 32-step table to 256 steps. */
static int sin_d(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    uint32_t p = ((uint32_t)deg * 256u) / 360u;      /* 0..255 */
    int a = kso_sin32(p >> 3);
    int b = kso_sin32((p >> 3) + 1u);
    int fr = (int)(p & 7u);
    return (a * (8 - fr) + b * fr) / 8;
}
static int cos_d(int deg) { return sin_d(deg + 90); }

/* Torus surface point, world units (max radius R+r). */
static void torus_pt(int u, int v, int R, int r, int *x, int *y, int *z) {
    int cv = cos_d(v);
    int ring = R + r * cv / 127;
    *x = ring * cos_d(u) / 127;
    *y = ring * sin_d(u) / 127;
    *z = r * sin_d(v) / 127;
}

/* Yaw then pitch, then perspective divide with a clamped divisor. */
static void proj(int x, int y, int z, int ay, int ax, int *ox, int *oy) {
    int sy = sin_d(ay), cy = cos_d(ay);
    int sx = sin_d(ax), cx = cos_d(ax);
    int x1 = (x * cy - z * sy) / 127;
    int z1 = (x * sy + z * cy) / 127;
    int y1 = (y * cx - z1 * sx) / 127;
    int z2 = (y * sx + z1 * cx) / 127;
    int f = 210 - z2;
    if (f < 110) f = 110;
    *ox = 32 + x1 * 38 / f;
    *oy = 60 + y1 * 38 / f;
}

/* Quantized yaw (2 deg per 100ms frame) with an eased 90-degree snap every
 * 5000ms. Profile sampled at 100ms frames: 0 -> -11 deg (anticipation
 * wind-up) -> +90 deg eased (snap) -> hold. Cumulative snaps keep the
 * cycle wrap seamless. */
static int torus_ay(uint32_t now) {
    int base = (int)((now / 100u) * 2u) % 360;
    uint32_t cycle = now % 5000u;
    uint32_t snaps = now / 5000u;
    int extra;
    if (cycle < 100u) {
        extra = -(int)(kmo_ease_out(cycle, 100u) * 11u / 1000u);
    } else if (cycle < 500u) {
        extra = -11 + (int)(kmo_ease_out(cycle - 100u, 400u) * 101u / 1000u);
    } else {
        extra = 90;
    }
    int ay = (base + (int)(snaps * 90u) + extra) % 360;
    if (ay < 0) ay += 360;
    return ay;
}

/* Edge plot: level 16 = solid, lower = Bayer-dithered ghost. */
static void tedge(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    if (level >= 16) kso_line(c, x0, y0, x1, y1, true);
    else kmo_line_d(c, x0, y0, x1, y1, level);
}

/* u-rings draw at `level`; v-rings are demoted to texture (max level 12)
 * so the u-grid reads as the hero structure. */
static void torus_grid(kso_canvas_t *c, uint32_t now, int pct, int ay, int level) {
    int R = 56 * pct / 100;
    int r = 24 * pct / 100;
    int ax = 20 + sin_d((int)(now / 700u) % 360) * 10 / 127;
    int vlevel = level > 12 ? 12 : level;
    for (int i = 0; i < 12; i++) {                  /* u rings every 30 deg */
        int u = i * 30, px = 0, py = 0;
        for (int v = 0; v <= 360; v += 20) {        /* sampled every 20 deg */
            int x, y, z, sx, sy;
            torus_pt(u, v, R, r, &x, &y, &z);
            proj(x, y, z, ay, ax, &sx, &sy);
            if (v > 0) tedge(c, px, py, sx, sy, level);
            px = sx; py = sy;
        }
    }
    for (int j = 0; j < 18; j++) {                  /* v rings every 20 deg */
        int v = j * 20, px = 0, py = 0;
        for (int u = 0; u <= 360; u += 30) {
            int x, y, z, sx, sy;
            torus_pt(u, v, R, r, &x, &y, &z);
            proj(x, y, z, ay, ax, &sx, &sy);
            if (u > 0) tedge(c, px, py, sx, sy, vlevel);
            px = sx; py = sy;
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
    int ay = torus_ay(now);
    /* Follow-through: dithered ghost pose during the snap window. */
    uint32_t cycle = now % 5000u;
    if (cycle >= 100u && cycle < 600u) {
        torus_grid(c, lag, 100, torus_ay(lag), 6);
    }
    torus_grid(c, now, 100, ay, 16);
    kso_draw_text_centered(c, 32, 2, "TORUS", true);
    kso_draw_text_centered(c, 32, 118, "U30 V20", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    int pct = 100 + kso_sin32(now / 200u) * 15 / 127;  /* 85..115 % breathe */
    int ay = torus_ay(now);
    uint32_t cycle = now % 5000u;
    if (cycle >= 100u && cycle < 600u) {
        torus_grid(c, lag, pct, torus_ay(lag), 6);
    }
    torus_grid(c, now, pct, ay, 16);
    /* 8-ray star spinning in the hole */
    uint32_t sp = (now / 100u) & 31u;
    for (int i = 0; i < 8; i++) {
        uint32_t ph = sp + (uint32_t)i * 4u;
        int ex = 32 + 11 * kso_sin32(ph + 8u) / 127;
        int ey = 60 + 11 * kso_sin32(ph) / 127;
        kso_line(c, 32, 60, ex, ey, true);
    }
    kso_fill_circle(c, 32, 60, 2, true);
    int ax = 20 + sin_d((int)(now / 700u) % 360) * 10 / 127;
    char b[4];
    kso_draw_text_centered(c, 32, 2, "VORTEX", true);
    fmt3(b, (unsigned)ay);
    kso_draw_text(c, 2, 106, "AY", true);
    kso_draw_text(c, 22, 106, b, true);
    fmt3(b, (unsigned)ax);
    kso_draw_text(c, 2, 118, "AX", true);
    kso_draw_text(c, 22, 118, b, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
