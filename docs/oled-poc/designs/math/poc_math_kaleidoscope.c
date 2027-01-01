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
 *
 * Motion: the master path is a dual-sine arc by construction (organic, no
 *   straight lines); its rate clocks (now/37, now/61) are ambient drift
 *   inside the continuous loop. The HERO replicas perform a bloom every
 *   4 s: each sector's stamp radius swells +1 px on a sine envelope,
 *   staggered 100 ms apart around the ring (capped at 500 ms). 
 *   ANTICIPATION: during the 100 ms before each bloom the master point
 *   contracts ~1 px (counter-move); FOLLOW-THROUGH: it materializes back
 *   through the Bayer matrix during the first 100 ms after, and the master
 *   trail ghosts fade through Bayer by age (100 ms steps). TEXTURE: the
 *   bounding ring (left) and the inner hexagon vertices (right) breathe
 *   through Bayer on a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define CX       32
#define CY       60
#define RING_R   31
#define SECT_L   8
#define SECT_R   6
#define BASE_R   8          /* sector base phase of the right half (pointy-top) */
#define BLOOM_MS 4000u      /* bloom cycle */
#define BLOOM_LEN 400u      /* per-sector bloom duration */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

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

/* Dotted bounding ring: one pixel per 32-step phase, breathing through
 * Bayer at `level` (TEXTURE). */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int ph = 0; ph < 32; ph++) {
        px_fade(c, cx + r * kso_sin32((uint32_t)ph + 8u) / 127,
                   cy - r * kso_sin32((uint32_t)ph) / 127, level);
    }
}

/* Fold angle a into one sector (triangle wave, scaled by S) and stamp one
 * dot per sector; odd sectors mirror the offset, giving mirror symmetry
 * across every sector boundary. HERO bloom: each sector's stamp radius
 * swells +1 px on a sine envelope, staggered 100 ms apart (cap 500 ms). */
static void replicas(kso_canvas_t *c, int cx, int cy, int r, int a,
                     int sectors, int base, uint32_t cyc) {
    if (sectors <= 0) return;
    int aa = (a - base + 32) % 32;
    int g = (aa * sectors) % 64;           /* position in a 2-sector period */
    int u = g <= 32 ? g : 64 - g;           /* folded offset, in a*S units */
    for (int k = 0; k < sectors; k++) {
        int st = k * 100;
        if (st > 500) st = 500;
        int extra = 0;
        if (cyc >= (uint32_t)st && cyc < (uint32_t)st + BLOOM_LEN) {
            int pl = kso_sin32((cyc - (uint32_t)st) * 16u / BLOOM_LEN);
            if (pl > 0) extra = pl / 64;    /* 0..1..0 swell */
        }
        int rr = r + extra;
        int off = (k & 1) ? (32 - u) : u;
        int ph = base + (32 * k + off) / sectors;
        int x = cx + rr * kso_sin32((uint32_t)ph + 8u) / 127;
        int y = cy - rr * kso_sin32((uint32_t)ph) / 127;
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

/* Shared master-point state with the bloom anticipation contract applied. */
static void master_at(const kso_state_t *s, int amp, int ay, int *dx, int *dy,
                      uint32_t *cyc) {
    master(s->now_ms, amp, ay, dx, dy);
    *cyc = s->now_ms % BLOOM_MS;
    /* anticipation: contract ~1 px during the 100 ms before each bloom */
    if (*cyc >= BLOOM_MS - 100u) {
        *dx = (*dx * 255) / 256;
        *dy = (*dy * 255) / 256;
    }
}

/* Master dot: solid at rest, Bayer materialize during the first 200 ms
 * after the bloom wrap (follow-through; 200 ms so it reads at 10 fps). */
static void master_dot(kso_canvas_t *c, int x, int y, uint32_t cyc) {
    if (cyc < 200u) {
        px_fade(c, x, y, (ease_out((int)(cyc * 256u / 200u)) * 16) / 256);
    } else {
        kso_fill_circle(c, x, y, 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int amp = amplitude(s->wpm);
    int ay = amp * 3 / 4;
    int dx, dy;
    uint32_t cyc;
    master_at(s, amp, ay, &dx, &dy, &cyc);

    kso_draw_text_centered(c, CX, 2, "KALEIDO", true);
    /* TEXTURE: bounding ring breathing through Bayer (6.4 s) */
    ring(c, CX, CY, RING_R, 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127);
    spokes(c, CX, CY, RING_R, SECT_L, 0);
    /* follow-through: master trail ghosts fade through Bayer by age */
    for (int j = 4; j >= 1; j--) {          /* 100 ms steps */
        int tx, ty;
        master(s->now_ms - (uint32_t)(j * 100), amp, ay, &tx, &ty);
        px_fade(c, CX + tx, CY - ty, 16 - j * 3);   /* 13,10,7,4 */
    }
    replicas(c, CX, CY, isqrt32(dx * dx + dy * dy), angle_of(dx, dy),
             SECT_L, 0, cyc);
    master_dot(c, CX + dx, CY - dy, cyc);
    kso_fill_circle(c, CX, CY, 1, true);

    kso_hline(c, 2, 97, 60, true);
    kso_draw_text_centered(c, CX, 103, "SECTORS 8", true);
    kso_draw_text(c, 4, 114, "AMP", true);
    draw_u32(c, 28, 114, (uint32_t)amp);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int amp = amplitude(s->wpm);
    int dx, dy;
    uint32_t cyc;
    master_at(s, amp, amp * 3 / 4, &dx, &dy, &cyc);

    kso_draw_text_centered(c, CX, 2, "HEX MATH", true);
    hexagon(c, CX, CY, RING_R, BASE_R);
    hexagon(c, CX, CY, RING_R / 2, BASE_R);
    /* TEXTURE: inner hexagon vertices breathing through Bayer (6.4 s) */
    int vlevel = 10 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;
    for (int k = 0; k < 6; k++) {
        int ph = BASE_R + (32 * k) / 6;
        px_fade(c, CX + (RING_R / 2) * kso_sin32((uint32_t)ph + 8u) / 127,
                   CY - (RING_R / 2) * kso_sin32((uint32_t)ph) / 127, vlevel);
    }
    spokes(c, CX, CY, RING_R, SECT_R, BASE_R);
    replicas(c, CX, CY, isqrt32(dx * dx + dy * dy), angle_of(dx, dy),
             SECT_R, BASE_R, cyc);
    master_dot(c, CX + dx, CY - dy, cyc);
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
