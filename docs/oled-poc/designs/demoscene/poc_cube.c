// Animation: always
/*
 * PoC 6 — "Wireframe Cube" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the cube spins forever and never idles. Every frame is a
 * pure function of now_ms — no persistent statics, no sleeps, no time
 * calls — so the same snapshot always renders a byte-identical frame.
 *
 * Rotation is integer fixed point: kso_sin32 values in [-127, 127] are
 * multiplied in and divided by 127 out. Yaw steps once per 400 ms
 * (12.8 s per revolution), pitch once per 600 ms (19.2 s per revolution).
 * Typing over 60 WPM doubles both rotation rates (200/300 ms), on both
 * halves so the two displays stay in sync. All step timers are multiples
 * of 100 ms.
 *
 * Left:  wireframe cube centered around y 56 + "CUBE" title.
 * Right: the same cube above a 3-line perspective floor + WPM digits.
 *
 * Motion: continuous rotation stays linear on purpose (ambient loop per
 * spec). Hero: the spinning cube. Support: corner dots, WPM readout.
 * Texture: the perspective floor, breathing with an ease-in-out pulse
 * staggered 100 ms per line. Follow-through: two Bayer-dithered ghost
 * projections of the corner dots trail the cube one and two yaw steps
 * behind, so the spin reads as eased rather than steppy. Restraint: no
 * extra spins or fades — one hero only.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* Model cube, half-size 40: corners at (+/-40, +/-40, +/-40). */
#define CUBE_HALF  40
#define CUBE_ZOFF  120                 /* view divisor = rotated z + 120 */
#define CUBE_SCALE 96                  /* perspective focal scale in px  */

/* Corner order: 0..3 at model z = -40, 4..7 at model z = +40. */
static const int8_t CUBE_VERTS[8][3] = {
    {-CUBE_HALF, -CUBE_HALF, -CUBE_HALF},
    { CUBE_HALF, -CUBE_HALF, -CUBE_HALF},
    { CUBE_HALF,  CUBE_HALF, -CUBE_HALF},
    {-CUBE_HALF,  CUBE_HALF, -CUBE_HALF},
    {-CUBE_HALF, -CUBE_HALF,  CUBE_HALF},
    { CUBE_HALF, -CUBE_HALF,  CUBE_HALF},
    { CUBE_HALF,  CUBE_HALF,  CUBE_HALF},
    {-CUBE_HALF,  CUBE_HALF,  CUBE_HALF},
};

/* The 12 edges as corner-index pairs: two square faces plus connectors. */
static const uint8_t CUBE_EDGES[12][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 0},   /* face at model z = -40 */
    {4, 5}, {5, 6}, {6, 7}, {7, 4},   /* face at model z = +40 */
    {0, 4}, {1, 5}, {2, 6}, {3, 7},   /* corner connectors     */
};

/*
 * Rotate the 8 corners by yaw then pitch, then perspective-project:
 *   d  = rotated z + CUBE_ZOFF, clamped to >= 32
 *   sx = 32 + X * CUBE_SCALE / d
 *   sy = 56 + Y * CUBE_SCALE / d
 * Rotated z spans roughly -69..69, so d spans ~51..189: the clamp is a
 * safety net that keeps the divisor positive — it can never divide by
 * zero. Truncation is sub-pixel, so plain integer division is fine.
 * `ms` is the animation clock (now_ms or a trailing ghost offset).
 */
static void project_cube(uint32_t ms, uint8_t wpm, int sx[8], int sy[8]) {
    uint32_t fast = (wpm > 60u) ? 1u : 0u;          /* >60 WPM: 2x spin */
    uint32_t yaw = ms / (fast ? 200u : 400u);
    uint32_t pit = ms / (fast ? 300u : 600u);
    int sa = kso_sin32(yaw), ca = kso_sin32(yaw + 8u); /* +8 steps = 90 deg */
    int sb = kso_sin32(pit), cb = kso_sin32(pit + 8u);
    for (int i = 0; i < 8; i++) {
        int x = CUBE_VERTS[i][0];
        int y = CUBE_VERTS[i][1];
        int z = CUBE_VERTS[i][2];
        int x1 = (x * ca + z * sa) / 127;   /* yaw about the vertical axis  */
        int z1 = (z * ca - x * sa) / 127;
        int y2 = (y * cb - z1 * sb) / 127;  /* pitch about the screen x axis */
        int z2 = (y * sb + z1 * cb) / 127;
        int d = z2 + CUBE_ZOFF;
        if (d < 32) d = 32;
        sx[i] = 32 + x1 * CUBE_SCALE / d;
        sy[i] = 56 + y2 * CUBE_SCALE / d;
    }
}

/* Wireframe: the 12 edges with 2x2 dots marking the projected corners,
 * plus two Bayer-dithered ghost dot frames trailing the rotation
 * (follow-through, one and two yaw steps behind). */
static void draw_cube(kso_canvas_t *c, const kso_state_t *s) {
    int sx[8], sy[8];
    project_cube(s->now_ms, s->wpm, sx, sy);
    for (int e = 0; e < 12; e++) {
        int a = CUBE_EDGES[e][0], b = CUBE_EDGES[e][1];
        kso_line(c, sx[a], sy[a], sx[b], sy[b], true);
    }
    for (int i = 0; i < 8; i++) {
        kso_fill_rect(c, sx[i] - 1, sy[i] - 1, 2, 2, true);
    }
    uint32_t step = (s->wpm > 60u) ? 200u : 400u;
    static const int ghost_level[2] = {6, 3};
    for (int g = 0; g < 2; g++) {
        int gx[8], gy[8];
        project_cube(s->now_ms - (uint32_t)(g + 1) * step, s->wpm, gx, gy);
        for (int i = 0; i < 8; i++) {
            kmo_dither_px(c, gx[i], gy[i], ghost_level[g]);
        }
    }
}

/*
 * Floor: three horizontal lines that widen and space apart toward the
 * viewer (24 -> 40 -> 58 px), like ground stripes receding to a low
 * horizon behind the hovering cube. Each line breathes +/-2 px with an
 * ease-in-out pulse (2 s cycle), staggered 100 ms per line (texture).
 */
static void draw_floor(kso_canvas_t *c, uint32_t now) {
    static const int base_w[3] = {24, 40, 58};
    static const int xs[3] = {20, 12, 3};
    static const int ys[3] = {100, 109, 122};
    for (int i = 0; i < 3; i++) {
        uint32_t cyc = (now + (uint32_t)i * 100u) % 2000u;
        int pulse = cyc < 1000u ? kmo_ease_in_out(cyc, 1000u)
                                : kmo_ease_in_out(2000u - cyc, 1000u);
        int w = base_w[i] + pulse * 4 / 1000 - 2;
        int x = xs[i] - (w - base_w[i]) / 2;
        kso_hline(c, x, ys[i], w, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "CUBE", true);
    draw_cube(c, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* WPM readout along the top row. */
    kso_draw_text(c, 2, 2, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 26, 2, n, true);

    draw_cube(c, s);
    draw_floor(c, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
