// Animation: always
/*
 * PoC 924 - "Math Knots" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: every frame is a pure function of (state, now_ms). Two torus
 * knots ride the integer 3D pipeline from PoC 16: the (p,q) curve
 * x=(2+cos(qt))cos(pt), y=(2+cos(qt))sin(pt), z=sin(qt) is sampled at 64
 * points per turn with a half-step-extended 64-step sine, rotated by a fixed
 * tilt plus a yaw derived from now_ms, then perspective-projected with a
 * clamped depth divisor.
 *
 * Left:  trefoil (p=2, q=3) as a closed 64-segment polyline with a dot on
 *        every vertex, labelled "P2 Q3".
 * Right: the (p,q)=(3,4) knot with its own tilt and spin, labelled "P3 Q4"
 *        plus a yaw readout in degrees; wpm quickens the spin (param only).
 *
 * Motion: the yaw spin keeps its linear loop (continuous ambient rotation,
 *   one full turn per 3200 ms left / 800-3200 ms right, all 100 ms
 *   quantized). Every 6400 ms the knot performs a tilt nod — the one "wow"
 *   moment: ANTICIPATION, a 100 ms counter-dip of the tilt phase; then an
 *   eased there-and-back nod (ease-in-out envelope, +2 phase steps) over
 *   800 ms; FOLLOW-THROUGH, the pre-nod pose lingers as a Bayer ghost that
 *   fades out with ease-in, and the label slides 1 px into place with
 *   ease-out after the nod. SUPPORT stagger: the right-half readouts
 *   re-reveal 100 ms apart at each nod (P3 Q4 at +100 ms, ROT at +200 ms)
 *   and the ROT value lags 100 ms behind the spin. TEXTURE: a dotted orbit
 *   ring breathes through Bayer on a 6.4 s loop. All beats quantized to
 *   100 ms.
 */
#include "oled_canvas.h"

#define KNOT_FOCAL 250
#define KNOT_FOV   440
#define KNOT_NSEG  64
#define NOD_MS     6400u   /* tilt nod cycle */
#define NOD_LEN    800u    /* eased nod duration */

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

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Sine with 64 steps per turn in [-127, 127]: even steps read the 32-step
 * table directly, odd steps average the two neighbouring table entries. */
static int sin64(uint32_t k) {
    k &= 63u;
    if ((k & 1u) == 0u) return kso_sin32(k >> 1);
    return (kso_sin32(k >> 1) + kso_sin32((k >> 1) + 1u)) / 2;
}

/* Rotate (x,y,z) around X by phx, then around Y by phy (32 phases = one turn). */
static void knot_rot3(int x, int y, int z, uint32_t phx, uint32_t phy,
                      int *ox, int *oy, int *oz) {
    int sa = kso_sin32(phx), ca = kso_sin32(phx + 8u);
    int sb = kso_sin32(phy), cb = kso_sin32(phy + 8u);
    int y1 = (y * ca - z * sa) / 127;
    int z1 = (y * sa + z * ca) / 127;
    *ox = (x * cb + z1 * sb) / 127;
    *oy = y1;
    *oz = (z1 * cb - x * sb) / 127;
}

/* Perspective divide: screen = center + coord * focal / (z + fov), clamped. */
static void knot_proj3(int x, int y, int z, int cx, int cy, int *px, int *py) {
    int d = z + KNOT_FOV;
    if (d < 24) d = 24;
    *px = cx + (x * KNOT_FOCAL) / d;
    *py = cy - (y * KNOT_FOCAL) / d;
}

/* Sample k of the (p,q) torus knot: rotate by tilt+yaw, then project. */
static void knot_pt(int p, int q, int k, uint32_t phx, uint32_t phy,
                    int cx, int cy, int *px, int *py) {
    uint32_t t = (uint32_t)k & 63u;
    int cq = sin64(t * (uint32_t)q + 16u);   /* cos(q t) */
    int sq = sin64(t * (uint32_t)q);         /* sin(q t) */
    int cp = sin64(t * (uint32_t)p + 16u);   /* cos(p t) */
    int sp = sin64(t * (uint32_t)p);         /* sin(p t) */
    int r  = 254 + cq;                        /* (2 + cos(q t)) * 127 */
    int x  = (r * cp) / 1270;                /* scaled by 127 * 10 */
    int y  = (r * sp) / 1270;
    int z  = sq / 6;
    int rx, ry, rz;
    knot_rot3(x, y, z, phx, phy, &rx, &ry, &rz);
    knot_proj3(rx, ry, rz, cx, cy, px, py);
}

/* Closed KNOT_NSEG-segment polyline through the knot, dot on every vertex.
 * fade 16 draws solid lines + dots; lower levels draw Bayer ghost dots. */
static void draw_knot(kso_canvas_t *c, int p, int q, uint32_t phx, uint32_t phy,
                      int cx, int cy, int fade) {
    int ax, ay, bx, by;
    knot_pt(p, q, 0, phx, phy, cx, cy, &ax, &ay);
    for (int k = 0; k < KNOT_NSEG; k++) {
        knot_pt(p, q, k + 1, phx, phy, cx, cy, &bx, &by);
        if (fade >= 16) {
            kso_line(c, ax, ay, bx, by, true);
            kso_fill_circle(c, ax, ay, 1, true);
        } else if (fade > 0) {
            px_fade(c, ax, ay, fade);
        }
        ax = bx;
        ay = by;
    }
}

/* Tilt nod state at cycle time cyc: anticipation dip during the first
 * 100 ms, then an eased there-and-back nod (ease-in-out envelope, +2 phase
 * steps) over NOD_LEN; ghost = follow-through fade level of the pre-nod
 * pose (0 = none). */
static uint32_t tilt_at(uint32_t cyc, uint32_t base, int *ghost) {
    *ghost = 0;
    if (cyc < 100u) return base - 1u;                 /* anticipation dip */
    if (cyc < 100u + NOD_LEN) {
        int prog = (int)((cyc - 100u) * 256u / NOD_LEN);
        int half = (prog < 128) ? ease_in_out(prog * 2)
                                : ease_in_out((256 - prog) * 2);
        *ghost = 6 - (6 * ease_in(prog)) / 256;       /* ghost fades out */
        return base + (uint32_t)((2 * half) / 256);
    }
    return base;
}

/* TEXTURE: dotted orbit ring breathing through Bayer (6.4 s). */
static void orbit_ring(kso_canvas_t *c, int cx, int cy, int r, uint32_t t) {
    int level = 8 + (kso_sin32(t / 200u) * 4) / 127;   /* 4..12 */
    for (uint32_t i = 0; i < 32u; i++) {
        px_fade(c, cx + r * kso_sin32(i + 8u) / 127,
                   cy - r * kso_sin32(i) / 127, level);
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
    uint32_t t = s->now_ms;
    uint32_t cyc = t % NOD_MS;
    uint32_t yaw = t / 100u;                 /* one turn per 3200 ms */
    int ghost;
    uint32_t phx = tilt_at(cyc, 5u, &ghost);

    kso_draw_text_centered(c, 32, 2, "TREFOIL", true);
    orbit_ring(c, 32, 62, 26, t);
    if (ghost > 0) draw_knot(c, 2, 3, 5u, yaw, 32, 62, ghost);
    draw_knot(c, 2, 3, phx, yaw, 32, 62, 16);

    /* follow-through: the label slides 1 px into place with ease-out
     * during the 100 ms after the nod completes */
    int ly = 118;
    if (cyc >= 100u + NOD_LEN && cyc < 200u + NOD_LEN) {
        ly += 1 - (ease_out((int)((cyc - 100u - NOD_LEN) * 256u / 100u)) + 128) / 256;
    }
    kso_draw_text_centered(c, 32, ly, "P2 Q3", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t cyc = t % NOD_MS;
    /* spin period quantized so a full turn is a multiple of 100 ms:
     * spd in {25,50,75,100} ms per phase step -> 800..3200 ms per turn */
    uint32_t spd = 100u - 25u * ((uint32_t)s->wpm / 32u);
    if (spd < 25u) spd = 25u;
    uint32_t yaw = t / spd;
    uint32_t yaw_lag = (t - 100u) / spd;     /* wrap-safe 100 ms lag */
    int ghost;
    uint32_t phx = tilt_at(cyc, 7u, &ghost);

    kso_draw_text_centered(c, 32, 2, "TORUS KNOT", true);
    orbit_ring(c, 32, 60, 26, t + 8u);
    if (ghost > 0) draw_knot(c, 3, 4, 7u, yaw, 32, 60, ghost);
    draw_knot(c, 3, 4, phx, yaw, 32, 60, 16);

    /* SUPPORT stagger: readouts re-reveal 100 ms apart at each nod, and
     * the ROT value lags 100 ms behind the spin (follow-through) */
    if (cyc >= 100u) kso_draw_text_centered(c, 32, 108, "P3 Q4", true);
    if (cyc >= 200u) {
        kso_draw_text(c, 2, 118, "ROT", true);
        draw_u32(c, 32, 118, (yaw_lag % 32u) * 45u / 4u);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
