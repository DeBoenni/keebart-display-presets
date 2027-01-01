// Animation: always
/*
 * PoC 928 - "Clifford" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the Clifford strange attractor
 *     x' = sin(a*y) + c*sin(a*x)
 *     y' = sin(b*x) + d*sin(b*y)
 * iterated in fixed point (scale 1024) from (0.1, 0) up to the current
 * sweep step, so every frame re-runs the orbit from scratch and the curve
 * grows segment by segment, sweeping again every 9 s. Sine comes from
 * kso_sin32 on scaled args, linearly interpolated to 32*32 phases per
 * turn. (a,b,c,d) cycle through three parameter sets every 6 s of now_ms;
 * Left always shows one set, Right the next one. (Classic pretty sets
 * collapse to a 10-point cycle under the 32-step sine grid, so these three
 * were picked to be chaotic in exact arithmetic and to trace clean curves
 * under the quantized map.)
 *
 * Left:  framed field, marching-ants crosshair, traced orbit with a head
 *        dot on the tip, "SET k" label.
 * Right: framed field, traced orbit with head dot, radar hand, "STEP n"
 *        readout, sweep progress bar and "S#" tag.
 *
 * Motion: the 9 s orbit sweep is driven by ease-in-out (slow start, fast
 *   middle, gentle settle) instead of a linear sawtooth — the HERO curve
 *   draws itself organically. Anticipation: the head dot shrinks one frame
 *   (100 ms) before the sweep wraps; follow-through: it fades back in
 *   through the Bayer matrix one frame after. Set changes are 300 ms Bayer
 *   crossfades: the new set materializes as dithered dots (ease-out) while
 *   the previous set ghosts out. SUPPORT: marching ants and the radar hand
 *   keep linear loops (continuous ambient motion), the right-half readouts
 *   re-reveal staggered 100 ms apart at each set change, and the SET label
 *   lags one frame. TEXTURE: corner dots breathe through the Bayer matrix
 *   on a 6.4 s loop. All visible beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define SUB      32                       /* interpolation substeps per table entry */
#define ANG_DIV  6434                     /* 1024^2 * 2*pi / (32*SUB): arg -> phase */
#define AMP      (127 * SUB)              /* sine amplitude in interpolated units */
#define MAX_STEP 3000u                    /* orbit steps per 9 s sweep */
#define SWEEP_MS 9000u                    /* eased sweep cycle (100 ms quantum) */
#define SET_MS   6000u                    /* dwell per parameter set */
#define XFADE_MS 300u                     /* Bayer crossfade between sets */
#define X_CLAMP  8192                     /* |x|,|y| <= 8.0 in fixed point */

#define FIELD_X 2
#define FIELD_Y 12
#define FIELD_W 60
#define FIELD_H 100
#define CX 32
#define CY 61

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

/* Three (a,b,c,d) sets in fixed point *1024. */
static const int32_t PARAMS[3][4] = {
    { -1843, -2048,  -410,  -922 },  /* -1.80, -2.00, -0.40, -0.90 */
    { -1208, -1464,  -696,  1946 },  /* -1.18, -1.43, -0.68,  1.90 */
    {  1966, -1444,  -809,  1065 },  /*  1.92, -1.41, -0.79,  1.04 */
};

/* Floor division: keeps negative sine args on the correct phase step. */
static int fdiv(int32_t n, int32_t d) {
    int q = n / d;
    if (n % d != 0 && (n < 0) != (d < 0)) q--;
    return q;
}

/* sin(prod / 1024^2) in units of AMP, via kso_sin32 + linear interpolation. */
static int sin_fx(int32_t prod) {
    int ph = fdiv(prod, ANG_DIV);
    int base = ph >> 5;
    int frac = ph & 31;
    int t0 = kso_sin32((uint32_t)base);
    int t1 = kso_sin32((uint32_t)(base + 1));
    return t0 * SUB + (t1 - t0) * frac / SUB;
}

/* One Clifford step in fixed point; x and y are value*1024. */
static void cliff_step(int32_t *x, int32_t *y, const int32_t *p) {
    int32_t a = p[0], b = p[1], c = p[2], d = p[3];
    int s_ay = sin_fx(a * *y);
    int s_ax = sin_fx(a * *x);
    int s_bx = sin_fx(b * *x);
    int s_by = sin_fx(b * *y);
    int32_t nx = fdiv(1024 * s_ay + c * s_ax, AMP);
    int32_t ny = fdiv(1024 * s_bx + d * s_by, AMP);
    if (nx > X_CLAMP) nx = X_CLAMP; else if (nx < -X_CLAMP) nx = -X_CLAMP;
    if (ny > X_CLAMP) ny = X_CLAMP; else if (ny < -X_CLAMP) ny = -X_CLAMP;
    *x = nx;
    *y = ny;
}

static int scr_x(int32_t x) { return CX + (int)((x * 26) >> 11); }
static int scr_y(int32_t y) { return CY - (int)((y * 44) >> 11); }

/* Shared per-frame motion state: eased sweep step count, set crossfade
 * level, head-dot radius (anticipation) and head fade (follow-through). */
struct motion_state {
    uint32_t steps;
    int set_fade;
    int head_r;
    int head_fade;
};

static void motion_at(uint32_t t, struct motion_state *ms) {
    uint32_t sweep_t = t % SWEEP_MS;
    int sprog = (int)(sweep_t * 256u / SWEEP_MS);
    ms->steps = (uint32_t)((MAX_STEP * (uint32_t)ease_in_out(sprog)) / 256u);
    uint32_t set_t = t % SET_MS;
    ms->set_fade = 16;
    if (set_t < XFADE_MS) {
        ms->set_fade = (ease_out((int)(set_t * 256u / XFADE_MS)) * 16) / 256;
    }
    /* anticipation: head shrinks one frame before the sweep wraps */
    ms->head_r = (sweep_t >= SWEEP_MS - 100u) ? 1 : 2;
    /* follow-through: head fades in over 200 ms after the wrap (reads at
     * 10 fps) */
    ms->head_fade = 16;
    if (sweep_t < 200u) {
        ms->head_fade = (ease_out((int)(sweep_t * 256u / 200u)) * 16) / 256;
    }
}

/* Re-iterate the orbit from (0.1, 0); fade 16 draws the solid polyline,
 * lower levels draw Bayer-dithered dots (materialize / ghost). Returns the
 * tip position through tx, ty. */
static void plot_orbit(kso_canvas_t *c, const int32_t *p, uint32_t steps,
                       int fade, int *tx, int *ty) {
    int32_t x = 102, y = 0;             /* (0.1, 0) in fixed point */
    int px = scr_x(x), py = scr_y(y);
    for (uint32_t i = 0; i < steps; i++) {
        int ox = px, oy = py;
        cliff_step(&x, &y, p);
        px = scr_x(x);
        py = scr_y(y);
        if (fade >= 16) {
            int dx = px > ox ? px - ox : ox - px;
            int dy = py > oy ? py - oy : oy - py;
            if (dx <= 6 && dy <= 6) kso_line(c, ox, oy, px, py, true);
            else kso_px(c, px, py, true);
        } else if (fade > 0) {
            px_fade(c, px, py, fade);
        }
    }
    *tx = px;
    *ty = py;
}

/* Head dot on the orbit tip: solid circle at full fade, Bayer dot while
 * materializing; radius carries the one-frame shrink anticipation. */
static void draw_head(kso_canvas_t *c, int tx, int ty, int r, int level) {
    if (level <= 0) return;
    if (level >= 16) kso_fill_circle(c, tx, ty, r, true);
    else px_fade(c, tx, ty, level);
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
    uint32_t set = (t / SET_MS) % 3u;
    uint32_t set_t = t % SET_MS;
    struct motion_state ms;
    motion_at(t, &ms);
    uint32_t ants = (t / 100u) % 4u;   /* marching-ants offset (100 ms) */

    kso_draw_text_centered(c, CX, 2, "CLIFFORD", true);
    kso_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, true);
    for (int x = FIELD_X + 2; x < FIELD_X + FIELD_W - 1; x++)
        if (((uint32_t)x + ants) % 4u == 0u) kso_px(c, x, CY, true);
    for (int y = FIELD_Y + 2; y < FIELD_Y + FIELD_H - 1; y++)
        if (((uint32_t)y + ants) % 4u == 0u) kso_px(c, CX, y, true);

    /* TEXTURE: corner dots breathing through the Bayer matrix (6.4 s) */
    int clevel = 6 + (kso_sin32(t / 200u) * 4) / 127;   /* 2..10 */
    px_fade(c, FIELD_X, FIELD_Y, clevel);
    px_fade(c, FIELD_X + FIELD_W - 1, FIELD_Y, clevel);
    px_fade(c, FIELD_X, FIELD_Y + FIELD_H - 1, clevel);
    px_fade(c, FIELD_X + FIELD_W - 1, FIELD_Y + FIELD_H - 1, clevel);

    /* HERO: orbit; during a set change the new set materializes as Bayer
     * dots while the previous set ghosts out (300 ms crossfade) */
    int tx, ty;
    plot_orbit(c, PARAMS[set], ms.steps, ms.set_fade, &tx, &ty);
    if (ms.set_fade < 16) {
        int gx, gy;
        plot_orbit(c, PARAMS[(set + 2u) % 3u], ms.steps, 16 - ms.set_fade, &gx, &gy);
    }
    draw_head(c, tx, ty, ms.head_r, (ms.head_fade * ms.set_fade) / 16);

    /* follow-through: SET label lags one frame behind the set change */
    int set_shown = (set_t < 100u) ? (int)((set + 2u) % 3u) : (int)set;
    char buf[6];
    buf[0] = 'S'; buf[1] = 'E'; buf[2] = 'T'; buf[3] = ' ';
    buf[4] = (char)('0' + set_shown);
    buf[5] = '\0';
    kso_draw_text_centered(c, CX, 116, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t set = ((t / SET_MS) + 1u) % 3u;
    uint32_t set_t = t % SET_MS;
    struct motion_state ms;
    motion_at(t, &ms);
    uint32_t ph = t / 100u;            /* radar hand phase (100 ms) */

    kso_draw_text_centered(c, CX, 2, "CLIFFORD", true);
    kso_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, true);
    kso_line(c, CX, CY,
             CX + kso_sin32(ph) * 44 / 127,
             CY - kso_sin32(ph + 8u) * 44 / 127, true);

    int tx, ty;
    plot_orbit(c, PARAMS[set], ms.steps, ms.set_fade, &tx, &ty);
    if (ms.set_fade < 16) {
        int gx, gy;
        plot_orbit(c, PARAMS[(set + 2u) % 3u], ms.steps, 16 - ms.set_fade, &gx, &gy);
    }
    draw_head(c, tx, ty, ms.head_r, (ms.head_fade * ms.set_fade) / 16);

    /* SUPPORT readouts re-reveal staggered 100 ms apart at each set change
     * (S# at +100 ms, STEP at +200 ms, bar at +300 ms; under the 500 ms cap) */
    if (set_t >= 100u) {
        char buf[3];
        buf[0] = 'S';
        buf[1] = (char)('0' + (int)set);
        buf[2] = '\0';
        kso_draw_text(c, 50, 15, buf, true);
    }
    if (set_t >= 200u) {
        kso_draw_text(c, 2, 114, "STEP", true);
        draw_u32(c, 32, 114, ms.steps);
    }
    if (set_t >= 300u) {
        kso_rect(c, 2, 122, 60, 5, true);          /* sweep progress bar */
        int w = (int)((ms.steps * 57u) / MAX_STEP);
        if (w > 0) kso_fill_rect(c, 3, 123, w, 3, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
