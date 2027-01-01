// Animation: always
/*
 * PoC 913 - "Euler Identity" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: one shared angle drives both halves. theta = pi * t with
 * t = now_ms / 1600 ms, i.e. phase = (now_ms / 100) & 31 in the 32-step
 * table, so the radius sweeps a full turn every 3200 ms and passes
 * theta = pi (phase 16, where e^{i*pi} + 1 = 0) twice per turn.
 * All trig is kso_sin32; cos(p) = kso_sin32(p + 8).
 *
 * Left:  unit circle radius 28 mid-field; the radius at theta, dashed
 *        projections of its tip onto both axes labeled COS / SIN, a solid
 *        arc from angle 0 to theta, the caption "e^i*PI+1=0" and a THETA
 *        degree readout.
 * Right: vector-sum picture: fixed vector +1 from origin O to B, the
 *        rotating unit vector e^{i*theta} starting at B, and their sum
 *        e^{i*theta}+1 drawn bold from O to the tip (which lands on O at
 *        theta = pi). The dotted guide circle is the tip's path, SUM
 *        labels the tip; WPM adds a glow of dots around the tip.
 *
 * Motion: the rotation keeps its linear loop (continuous ambient motion,
 *   one 1/32 turn per 100 ms frame), but the theta = pi moment — the one
 *   "wow" — is choreographed: ANTICIPATION at phase 15 the rotating vector
 *   shortens 1 px (counter-move before the sum vanishes); at phase 16 the
 *   "0" marker fades in through the Bayer matrix with ease-out; at phase 17
 *   it holds solid one extra frame (follow-through linger). SUPPORT
 *   stagger: the SIN label settles one frame (100 ms) behind the COS label.
 *   TEXTURE: the guide circle and the WPM glow dots breathe through the
 *   Bayer matrix on a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define EUL_CX    32
#define EUL_CY    62
#define EUL_R     28
#define EUL_ARC_R 23
#define TURN_MS   3200u   /* full turn: 32 steps x 100 ms */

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

/* Dithered text: every font pixel through the Bayer matrix at `level`. */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = (unsigned char)'?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) px_fade(c, x + col, y + row, level);
            }
        }
    }
}

static int clampi(int v, int lo, int hi) {

    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Dashed axis-aligned runs (gap of one pixel), used for projections. */
static void dash_h(kso_canvas_t *c, int x, int y, int w) {

    for (int i = 0; i < w; i += 2) kso_px(c, x + i, y, true);
}

static void dash_v(kso_canvas_t *c, int x, int y, int h) {

    for (int j = 0; j < h; j += 2) kso_px(c, x, y + j, true);
}

/* Dotted circle of radius r: one pixel per table step, breathing through
 * the Bayer matrix at `level` (TEXTURE layer). */
static void dot_circle(kso_canvas_t *c, int cx, int cy, int r, int level) {

    for (uint32_t i = 0; i < 32u; i++) {
        int px = cx + r * kso_sin32(i + 8u) / 127;
        int py = cy - r * kso_sin32(i) / 127;
        px_fade(c, px, py, level);
    }
}

/* Solid arc from angle 0 to phase `ph` at radius r, 4 sub-steps per step. */
static void sweep_arc(kso_canvas_t *c, int cx, int cy, int r, uint32_t ph) {

    if (ph == 0u) return;
    int lx = cx + r * kso_sin32(8u) / 127;
    int ly = cy;
    for (uint32_t i = 1u; i <= ph * 4u; i++) {
        uint32_t a = i >> 2;                    /* 0..ph, <= 31 */
        int ax = cx + r * kso_sin32(a + 8u) / 127;
        int ay = cy - r * kso_sin32(a) / 127;
        kso_line(c, lx, ly, ax, ay, true);
        lx = ax;
        ly = ay;
    }
}

static int u32_to_str(char *out, uint32_t v) {

    char tmp[10];
    int n = 0;
    if (v == 0u) {
        out[0] = '0';
        out[1] = '\0';
        return 1;
    }
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < n; i++) out[i] = tmp[n - 1 - i];
    out[n] = '\0';
    return n;
}

/* "THETA nnn" centered; nnn is the angle in degrees (0..348). */
static void theta_line(kso_canvas_t *c, int y, uint32_t ph) {

    char line[16];
    int k = 0;
    const char *p = "THETA ";
    while (*p) line[k++] = *p++;
    u32_to_str(line + k, ph * 45u / 4u);
    kso_draw_text_centered(c, 32, y, line, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {

    uint32_t ph = (s->now_ms / 100u) & 31u;      /* one step per 100 ms frame */
    int cx = EUL_CX, cy = EUL_CY, r = EUL_R;
    /* anticipation: one frame before theta = pi the radius shortens 1 px */
    int r_eff = (ph == 15u) ? r - 1 : r;

    kso_draw_text_centered(c, 32, 2, "e^i*PI+1=0", true);

    /* TEXTURE: guide circle breathing through the Bayer matrix (6.4 s) */
    dot_circle(c, cx, cy, r, 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127);
    kso_hline(c, 2, cy, 60, true);              /* x axis (COS) */
    kso_vline(c, cx, cy - r - 2, 2 * r + 5, true); /* y axis (SIN) */

    int tx = cx + r_eff * kso_sin32(ph + 8u) / 127; /* tip of e^{i*theta} */
    int ty = cy - r_eff * kso_sin32(ph) / 127;

    sweep_arc(c, cx, cy, EUL_ARC_R, ph);        /* arc marking theta */
    kso_line(c, cx, cy, tx, ty, true);           /* the radius */
    kso_fill_circle(c, tx, ty, 1, true);

    if (tx >= cx) dash_h(c, cx, ty, tx - cx);
    else          dash_h(c, tx, ty, cx - tx);    /* projection to y axis */
    if (ty <= cy) dash_v(c, tx, ty, cy - ty);
    else          dash_v(c, tx, cy, ty - cy); /* projection to x axis */

    kso_draw_text(c, clampi(tx - 8, 2, 43), cy + 3, "COS", true);
    /* SUPPORT stagger: the SIN label settles one frame behind the COS label */
    uint32_t ph_prev = (ph + 31u) & 31u;
    int ty_prev = cy - r * kso_sin32(ph_prev) / 127;
    kso_draw_text(c, 3, clampi(ty_prev - 3, 33, 84), "SIN", true);

    theta_line(c, 112, ph);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {

    uint32_t ph = (s->now_ms / 100u) & 31u;
    int ox = 14, oy = 74, r = 24;
    int r_eff = (ph == 15u) ? r - 1 : r;   /* same anticipation as the left */
    int bx = ox + r, by = oy;                   /* end of fixed +1 vector */
    int tx = bx + r_eff * kso_sin32(ph + 8u) / 127; /* tip of e^{i*theta} + 1 */
    int ty = by - r_eff * kso_sin32(ph) / 127;

    kso_draw_text_centered(c, 32, 2, "VECTOR SUM", true);

    dot_circle(c, bx, by, r, 10 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127);
    kso_line(c, ox, oy, bx, by, true);           /* fixed +1 */
    kso_line(c, bx, by, tx, ty, true);           /* rotating e^{i*theta} */
    kso_line(c, ox, oy, tx, ty, true);          /* bold sum ... */
    kso_line(c, ox, oy + 1, tx, ty + 1, true);  /* ... two px thick */
    kso_fill_circle(c, ox, oy, 1, true);
    kso_fill_circle(c, tx, ty, 1, true);

    kso_draw_text(c, 4, oy + 3, "O", true);
    kso_draw_text(c, (ox + bx) / 2 - 3, oy - 10, "+1", true);
    kso_draw_text(c, clampi((bx + tx) / 2 - 6, 2, 50),
                     clampi((by + ty) / 2 + 3, 40, 112), "e^i", true);
    kso_draw_text(c, clampi(tx - 9, 2, 45), clampi(ty - 11, 40, 112), "SUM", true);

    /* the wow moment: at theta = pi the sum vanishes. The "0" marker fades
     * in through the Bayer matrix at phase 16 (ease-out over the frame) and
     * lingers one extra frame at phase 17 (follow-through). */
    if (ph == 16u) {
        /* half-dithered at the frame boundary so the fade reads at 10 fps */
        int t_in = (int)(s->now_ms % 100u);
        draw_text_fade(c, ox + 3, oy - 9, "0",
                       8 + (ease_out(t_in * 256 / 100) * 8) / 256);
    } else if (ph == 17u) {
        kso_draw_text(c, ox + 3, oy - 9, "0", true);
    }

    /* typing intensity: glow dots orbiting the tip, Bayer-dithered and
     * breathing (TEXTURE) instead of solid */
    int glow = (int)s->wpm / 14;
    if (glow > 8) glow = 8;
    for (int i = 0; i < glow; i++) {
        int lvl = 10 + (kso_sin32(s->now_ms / 200u + (uint32_t)i * 8u) * 4) / 127;
        px_fade(c, tx + 3 * kso_sin32((uint32_t)i * 8u + 8u) / 127,
                   ty - 3 * kso_sin32((uint32_t)i * 8u) / 127, lvl);
    }

    theta_line(c, 114, ph);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {

    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
