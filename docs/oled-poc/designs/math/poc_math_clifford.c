// Animation: always
/*
 * PoC 928 - "Clifford" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the Clifford strange attractor
 *     x' = sin(a*y) + c*sin(a*x)
 *     y' = sin(b*x) + d*sin(b*y)
 * iterated in fixed point (scale 1024) from (0.1, 0) up to
 * step = (now_ms/3) % 3000, so every frame re-runs the orbit from scratch
 * and the curve grows segment by segment, sweeping again every 9 s.
 * Sine comes from kso_sin32 on scaled args, linearly interpolated to
 * 32*32 phases per turn. (a,b,c,d) cycle through three parameter sets
 * every 6 s of now_ms; Left always shows one set, Right the next one.
 * (Classic pretty sets collapse to a 10-point cycle under the 32-step
 * sine grid, so these three were picked to be chaotic in exact arithmetic
 * and to trace clean curves under the quantized map.)
 *
 * Left:  framed field, marching-ants crosshair, traced orbit with a head
 *        dot on the tip, "SET k" label.
 * Right: framed field, traced orbit with head dot, radar hand, "STEP n"
 *        readout, sweep progress bar and "S#" tag.
 */
#include "oled_canvas.h"

#define SUB      32                       /* interpolation substeps per table entry */
#define ANG_DIV  6434                     /* 1024^2 * 2*pi / (32*SUB): arg -> phase */
#define AMP      (127 * SUB)              /* sine amplitude in interpolated units */
#define MAX_STEP 3000u
#define STEP_MS  3u
#define SET_MS   6000u
#define X_CLAMP  8192                     /* |x|,|y| <= 8.0 in fixed point */

#define FIELD_X 2
#define FIELD_Y 12
#define FIELD_W 60
#define FIELD_H 100
#define CX 32
#define CY 61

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

/* Re-iterate the orbit from (0.1, 0); draw dots, joining close steps. */
static void plot_orbit(kso_canvas_t *c, const int32_t *p, uint32_t steps,
                      bool head) {
    int32_t x = 102, y = 0;             /* (0.1, 0) in fixed point */
    int px = scr_x(x), py = scr_y(y);
    for (uint32_t i = 0; i < steps; i++) {
        int ox = px, oy = py;
        cliff_step(&x, &y, p);
        px = scr_x(x);
        py = scr_y(y);
        int dx = px > ox ? px - ox : ox - px;
        int dy = py > oy ? py - oy : oy - py;
        if (dx <= 6 && dy <= 6) kso_line(c, ox, oy, px, py, true);
        else kso_px(c, px, py, true);
    }
    if (head) kso_fill_circle(c, px, py, 2, true);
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
    uint32_t set = (s->now_ms / SET_MS) % 3u;
    uint32_t steps = (s->now_ms / STEP_MS) % MAX_STEP;
    uint32_t ants = (s->now_ms / 120u) % 4u;   /* marching-ants offset */

    kso_draw_text_centered(c, CX, 2, "CLIFFORD", true);
    kso_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, true);
    for (int x = FIELD_X + 2; x < FIELD_X + FIELD_W - 1; x++)
        if (((uint32_t)x + ants) % 4u == 0u) kso_px(c, x, CY, true);
    for (int y = FIELD_Y + 2; y < FIELD_Y + FIELD_H - 1; y++)
        if (((uint32_t)y + ants) % 4u == 0u) kso_px(c, CX, y, true);
    plot_orbit(c, PARAMS[set], steps, true);

    char buf[6];
    buf[0] = 'S'; buf[1] = 'E'; buf[2] = 'T'; buf[3] = ' ';
    buf[4] = (char)('0' + (int)set);
    buf[5] = '\0';
    kso_draw_text_centered(c, CX, 116, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t set = ((s->now_ms / SET_MS) + 1u) % 3u;
    uint32_t steps = (s->now_ms / STEP_MS) % MAX_STEP;
    uint32_t ph = s->now_ms / 97u;            /* radar hand phase */

    kso_draw_text_centered(c, CX, 2, "CLIFFORD", true);
    kso_rect(c, FIELD_X, FIELD_Y, FIELD_W, FIELD_H, true);
    kso_line(c, CX, CY,
             CX + kso_sin32(ph) * 44 / 127,
             CY - kso_sin32(ph + 8u) * 44 / 127, true);
    plot_orbit(c, PARAMS[set], steps, true);

    char buf[3];
    buf[0] = 'S';
    buf[1] = (char)('0' + (int)set);
    buf[2] = '\0';
    kso_draw_text(c, 50, 15, buf, true);

    kso_draw_text(c, 2, 114, "STEP", true);
    draw_u32(c, 32, 114, steps);
    kso_rect(c, 2, 122, 60, 5, true);          /* sweep progress bar */
    int w = (int)((steps * 57u) / MAX_STEP);
    if (w > 0) kso_fill_rect(c, 3, 123, w, 3, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
