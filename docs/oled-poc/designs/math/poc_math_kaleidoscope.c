// Animation: always
/*
 * PoC 916 - "Math Kaleidoscope" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: every frame is pure arithmetic on now_ms, no hidden state.
 * One master point p(t) rides a Lissajous-ish path built from two kso_sin32
 * phases advancing at incommensurate rates (now_ms/37 and now_ms/61). Its
 * polar angle is measured in 32-step units with an integer atan2, folded by
 * reflection into a single sector, and replicated S times around the centre.
 * wpm scales the master-point amplitude, never the base layout.
 *
 * Left:  S=8 kaleidoscope - bounding ring, 8 sector spokes, 8 mirrored
 *        replica dots plus a short trail of the master point.
 * Right: S=6 kaleidoscope inside a hexagon frame with "SECTORS 6" text.
 */
#include "oled_canvas.h"

#define CX       32
#define CY       60
#define RING_R   31
#define SECT_L   8
#define SECT_R   6
#define BASE_R   8          /* sector base phase of the right half (pointy-top) */

/* Integer atan2 in 32-step units: phase 0 on +x, 8 on +y, counter-clockwise.
 * Octant reduction plus atan(t) ~= t / (1 + 0.28 t^2), all in int32. */
static int angle_of(int dx, int dy) {
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    int m = ax > ay ? ax : ay;      /* larger leg */
    int n = ax > ay ? ay : ax;      /* smaller leg */
    if (m == 0) return 0;
    int s = (512 * n * m) / (100 * m * m + 28 * n * n);   /* 0..4 steps */
    if (s > 4) s = 4;
    int p;
    if (ax >= ay) {                 /* near a horizontal axis */
        if (dx >= 0 && dy >= 0)      p = s;
        else if (dx < 0 && dy >= 0) p = 16 - s;
        else if (dx < 0 && dy < 0)  p = 16 + s;
        else                        p = 32 - s;
    } else {                        /* near a vertical axis */
        if (dx >= 0 && dy >= 0)      p = 8 - s;
        else if (dx < 0 && dy >= 0) p = 8 + s;
        else if (dx < 0 && dy < 0)  p = 24 - s;
        else                        p = 24 + s;
    }
    return p & 31;
}

/* Bounded integer square root (d <= 2 * 24^2 here, so r <= 34). */
static int isqrt32(int d) {
    int r = 0;
    while ((r + 1) * (r + 1) <= d) r++;
    return r;
}

/* Master point offset from the centre, +y up: two sines at coprime rates. */
static void master(uint32_t now, int ax, int ay, int *dx, int *dy) {
    *dx = kso_sin32(now / 37u) * ax / 127;
    *dy = kso_sin32(now / 61u + 11u) * ay / 127;
}

/* Thin spokes from the centre to the rim at every sector boundary. */
static void spokes(kso_canvas_t *c, int cx, int cy, int len, int sectors, int base) {
    if (sectors <= 0) return;
    for (int k = 0; k < sectors; k++) {
        int ph = base + (32 * k) / sectors;
        int x2 = cx + len * kso_sin32((uint32_t)ph + 8u) / 127;
        int y2 = cy - len * kso_sin32((uint32_t)ph) / 127;
        kso_line(c, cx, cy, x2, y2, true);
    }
}

/* Dotted bounding ring: one pixel per 32-step phase. */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int ph = 0; ph < 32; ph++) {
        kso_px(c, cx + r * kso_sin32((uint32_t)ph + 8u) / 127,
                  cy - r * kso_sin32((uint32_t)ph) / 127, true);
    }
}

/* Fold angle a into one sector (triangle wave, scaled by S) and stamp one
 * dot per sector; odd sectors mirror the offset, giving mirror symmetry
 * across every sector boundary. */
static void replicas(kso_canvas_t *c, int cx, int cy, int r, int a,
                     int sectors, int base) {
    if (sectors <= 0) return;
    int aa = (a - base + 32) % 32;
    int g = (aa * sectors) % 64;           /* position in a 2-sector period */
    int u = g <= 32 ? g : 64 - g;           /* folded offset, in a*S units */
    for (int k = 0; k < sectors; k++) {
        int off = (k & 1) ? (32 - u) : u;
        int ph = base + (32 * k + off) / sectors;
        int x = cx + r * kso_sin32((uint32_t)ph + 8u) / 127;
        int y = cy - r * kso_sin32((uint32_t)ph) / 127;
        kso_fill_circle(c, x, y, 2, true);
    }
}

/* Hexagon frame through the six sector-boundary phases. */
static void hexagon(kso_canvas_t *c, int cx, int cy, int r, int base) {
    int vx[6], vy[6];
    for (int k = 0; k < 6; k++) {
        int ph = base + (32 * k) / 6;
        vx[k] = cx + r * kso_sin32((uint32_t)ph + 8u) / 127;
        vy[k] = cy - r * kso_sin32((uint32_t)ph) / 127;
    }
    for (int k = 0; k < 6; k++) {
        kso_line(c, vx[k], vy[k], vx[(k + 1) % 6], vy[(k + 1) % 6], true);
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

/* wpm drives the master-point amplitude, clamped to stay inside the ring. */
static int amplitude(uint8_t wpm) {
    int amp = 10 + (int)wpm / 6;
    if (amp > 24) amp = 24;
    return amp;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int amp = amplitude(s->wpm);
    int ay = amp * 3 / 4;
    int dx, dy;
    master(s->now_ms, amp, ay, &dx, &dy);

    kso_draw_text_centered(c, CX, 2, "KALEIDO", true);
    ring(c, CX, CY, RING_R);
    spokes(c, CX, CY, RING_R, SECT_L, 0);
    for (int j = 4; j >= 1; j--) {          /* short trail of the master */
        int tx, ty;
        master(s->now_ms - (uint32_t)(j * 120), amp, ay, &tx, &ty);
        kso_px(c, CX + tx, CY - ty, true);
    }
    replicas(c, CX, CY, isqrt32(dx * dx + dy * dy), angle_of(dx, dy), SECT_L, 0);
    kso_fill_circle(c, CX + dx, CY - dy, 1, true);
    kso_fill_circle(c, CX, CY, 1, true);

    kso_hline(c, 2, 97, 60, true);
    kso_draw_text_centered(c, CX, 103, "SECTORS 8", true);
    kso_draw_text(c, 4, 114, "AMP", true);
    draw_u32(c, 28, 114, (uint32_t)amp);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int amp = amplitude(s->wpm);
    int dx, dy;
    master(s->now_ms, amp, amp * 3 / 4, &dx, &dy);

    kso_draw_text_centered(c, CX, 2, "HEX MATH", true);
    hexagon(c, CX, CY, RING_R, BASE_R);
    hexagon(c, CX, CY, RING_R / 2, BASE_R);
    spokes(c, CX, CY, RING_R, SECT_R, BASE_R);
    replicas(c, CX, CY, isqrt32(dx * dx + dy * dy), angle_of(dx, dy), SECT_R, BASE_R);
    kso_fill_circle(c, CX + dx, CY - dy, 1, true);
    kso_fill_circle(c, CX, CY, 1, true);

    kso_hline(c, 2, 97, 60, true);
    kso_draw_text_centered(c, CX, 103, "SECTORS 6", true);
    kso_draw_text(c, 4, 114, "WPM", true);
    draw_u32(c, 28, 114, (uint32_t)s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
