// Animation: always
/*
 * PoC 320 — "Tesseract" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A 4D hypercube — 16 vertices, 32 edges —
 * turning from now_ms alone: the vertices rotate in two independent 4D
 * planes (XW and YZ) through the 32-step sine table, get a 4D perspective
 * divide onto 3D, a slow 3D view rotation, and a final perspective divide
 * guarded against a zero depth, so one snapshot paints one frame.
 *
 * Left:  the full tesseract, all 32 edges plus 16 vertex dots, with a
 *        Bayer-dithered ghost wireframe one frame behind.
 * Right: the two cubic cells separated — the w = +A cell solid, the
 *        w = -A cell dithered, the sixteen connecting edges fainter — plus
 *        an XW/YZ phase readout.
 *
 * Motion: all clocks quantized to 100 ms. Hero event: every 8000 ms the XW
 * plane performs an eased quarter-turn — a 100 ms counter-rotation wind-up
 * (anticipation, -1 step), then an ease-out sweep of +8 steps over 400 ms,
 * held until the next cycle (cumulative snaps keep the wrap seamless); the
 * YZ plane drifts continuously at an incommensurate rate, so the tumble
 * never repeats. Support: cell view + phase telemetry (exact). Texture:
 * ghost wireframe one 100 ms frame behind (follow-through). One "wow" per
 * 8 s (restraint).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define TES_A     18    /* half side in 4D */
#define TES_F4    170   /* 4D perspective numerator */
#define TES_D4    150   /* 4D viewer distance */
#define TES_FOCAL 250
#define TES_FOV   440
#define TES_CX    32
#define TES_CY    62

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
    int d = z + TES_FOV;
    if (d < TES_FOV / 2) d = TES_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
}

/* Full 4D -> 3D -> 2D pipeline for vertex b (bit k set = coordinate +A). */
static void tes_point(uint32_t b, uint32_t p1, uint32_t p2,
                      uint32_t yaw3, uint32_t tilt3, int focal, int *px, int *py) {
    int x = (b & 1u) ? TES_A : -TES_A;
    int y = (b & 2u) ? TES_A : -TES_A;
    int z = (b & 4u) ? TES_A : -TES_A;
    int w = (b & 8u) ? TES_A : -TES_A;
    int s1 = kso_sin32(p1), c1 = kso_sin32(p1 + 8u);
    int s2 = kso_sin32(p2), c2 = kso_sin32(p2 + 8u);
    int x1 = (x * c1 - w * s1) / 127;      /* rotate in the XW plane */
    int w1 = (x * s1 + w * c1) / 127;
    int y1 = (y * c2 - z * s2) / 127;      /* rotate in the YZ plane */
    int z1 = (y * s2 + z * c2) / 127;
    int den = TES_D4 + w1;                 /* 4D perspective onto 3D */
    if (den < TES_D4 / 2) den = TES_D4 / 2;
    int x3 = x1 * TES_F4 / den;
    int y3 = y1 * TES_F4 / den;
    int z3 = z1 * TES_F4 / den;
    int rx, ry, rz;
    rot_xy(x3, y3, z3, tilt3, yaw3, &rx, &ry, &rz);
    project(rx, ry, rz, TES_CX, TES_CY, focal, px, py);
}

/* Tilt wanders over 3 to 5 of 32 steps on a 48 s cycle. */
static uint32_t tilt_of(uint32_t t) {
    int w = kso_sin32(t / 1500u);
    return (uint32_t)(4 + w / 64);
}

/* XW phase: continuous drift plus an eased quarter-turn every 8000 ms —
 * 100 ms counter-rotation wind-up (anticipation), then an ease-out sweep
 * of +8 steps over 400 ms, held until the next cycle. */
static uint32_t xw_phase(uint32_t now) {
    uint32_t base = now / 120u;
    uint32_t cycle = now % 8000u;
    uint32_t snaps = now / 8000u;
    int extra;
    if (cycle < 100u) extra = -1;
    else if (cycle < 500u) extra = kmo_ease_out(cycle - 100u, 400u) * 8 / 1000;
    else extra = 8;
    return (uint32_t)((int)base + (int)(snaps * 8u) + extra);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int px[16], py[16], gx[16], gy[16];
    uint32_t p1 = xw_phase(s->now_ms);
    uint32_t p2 = s->now_ms / 170u;
    uint32_t yaw3 = s->now_ms / 300u;
    uint32_t tilt3 = tilt_of(s->now_ms);
    uint32_t b;
    int k;

    kso_draw_text_centered(c, 32, 1, "TESSERACT", true);

    /* Follow-through: ghost wireframe one 100 ms frame behind, dithered. */
    uint32_t gp1 = xw_phase(s->now_ms - 100u);
    uint32_t gp2 = (s->now_ms - 100u) / 170u;
    uint32_t gyaw3 = (s->now_ms - 100u) / 300u;
    for (b = 0; b < 16u; b++) {
        tes_point(b, gp1, gp2, gyaw3, tilt3, TES_FOCAL, &gx[b], &gy[b]);
    }
    for (b = 0; b < 16u; b++) {
        for (k = 0; k < 4; k++) {
            uint32_t j = b ^ (1u << k);
            if (j > b) {
                kmo_line_d(c, gx[b], gy[b], gx[j], gy[j], 4);
            }
        }
    }

    for (b = 0; b < 16u; b++) {
        tes_point(b, p1, p2, yaw3, tilt3, TES_FOCAL, &px[b], &py[b]);
    }
    for (b = 0; b < 16u; b++) {
        for (k = 0; k < 4; k++) {
            uint32_t j = b ^ (1u << k);
            if (j > b) {
                kso_line(c, px[b], py[b], px[j], py[j], true);
            }
        }
    }
    for (b = 0; b < 16u; b++) kso_fill_circle(c, px[b], py[b], 1, true);

    kso_draw_text_centered(c, 32, 118, "16V / 32E", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int px[16], py[16];
    uint32_t p1 = xw_phase(s->now_ms);
    uint32_t p2 = s->now_ms / 170u;
    uint32_t yaw3 = s->now_ms / 400u;                /* own slower view */
    uint32_t tilt3 = tilt_of(s->now_ms);
    uint32_t b;
    int k;

    kso_draw_text_centered(c, 32, 1, "CELL VIEW", true);

    for (b = 0; b < 16u; b++) {
        tes_point(b, p1, p2, yaw3, tilt3, TES_FOCAL, &px[b], &py[b]);
    }
    for (b = 0; b < 16u; b++) {
        for (k = 0; k < 4; k++) {
            uint32_t j = b ^ (1u << k);
            if (j <= b) continue;
            if ((b & 8u) == (j & 8u)) {
                /* inside one cubic cell: w = +A solid, w = -A dithered */
                if (b & 8u) kso_line(c, px[b], py[b], px[j], py[j], true);
                else kmo_line_d(c, px[b], py[b], px[j], py[j], 6);
            } else {
                /* the sixteen edges connecting the two cells */
                kmo_line_d(c, px[b], py[b], px[j], py[j], 10);
            }
        }
    }

    /* phase telemetry: XW and YZ plane positions, 0..31 each */
    char buf[10];
    uint32_t d1 = p1 & 31u, d2 = p2 & 31u;
    buf[0] = 'X'; buf[1] = 'W';
    buf[2] = (char)('0' + (int)(d1 / 10u));
    buf[3] = (char)('0' + (int)(d1 % 10u));
    buf[4] = ' ';
    buf[5] = 'Y'; buf[6] = 'Z';
    buf[7] = (char)('0' + (int)(d2 / 10u));
    buf[8] = (char)('0' + (int)(d2 % 10u));
    buf[9] = '\0';
    kso_draw_text_centered(c, 32, 118, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
