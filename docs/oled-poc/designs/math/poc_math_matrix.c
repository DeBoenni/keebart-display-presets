// Animation: always
/*
 * PoC 914 - "Math Matrix" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a manim-style 2x2 matrix transform, pure arithmetic on
 * now_ms. M(t) = R(t) * Sh(k) with R the 32-step rotation (a=d=cos, b=-sin,
 * c=sin from kso_sin32, cos(p)=kso_sin32(p+8)) and Sh a shear that steps
 * through {0, 40, -40, 63} on an eased staircase. Entries are integers in
 * [-190,190]; a point p maps as x' = (a*x + b*y)/127, y' = (c*x + d*y)/127.
 *
 * Left:  an 8x8 lattice of grid lines; every lattice point is mapped through
 *        M(t) and each grid line is redrawn as a warped polyline, with the
 *        transformed basis vectors e1, e2 drawn from the origin.
 * Right: a fixed 13x13 house sprite (row-major MSB-first mask, the layout
 *        kso_blit_mask uses) with every set pixel mapped through the same
 *        M(t) at 2x, plus the matrix printed as signed entries like
 *        "[  71  -71]" under the label "M(t)".
 *
 * Motion: the rotation keeps its linear loop (continuous ambient spin, one
 *   turn per 3200 ms), but the shear is choreographed as an eased staircase:
 *   every 800-1600 ms (wpm quickens the slot, always a 100 ms multiple) the
 *   shear target changes and the value travels with ease-in-out over 600 ms,
 *   then holds. ANTICIPATION: during the first 100 ms of each slot the shear
 *   counter-moves up to 4 units away from the target, easing back exactly as
 *   the move begins. FOLLOW-THROUGH: the right half runs one frame behind —
 *   the house sprite and the second matrix row use M(t - 100 ms), and the
 *   basis-vector tips leave a Bayer ghost at their previous position; the
 *   ANG readout lags 100 ms. TEXTURE: frame corners breathe through Bayer on
 *   a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define GRID_N    8
#define GRID_STEP 6
#define LEFT_CX   32
#define LEFT_CY   58
#define LEFT_DIV  254              /* grid at half scale so it always fits */
#define SPR_CX    32
#define SPR_CY    76
#define SPR_DIV   127
#define SPR_SCALE 2
#define SHEAR_MOVE_MS 600u         /* eased travel between shear targets */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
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

static const int8_t GC[GRID_N] = { -21, -15, -9, -3, 3, 9, 15, 21 };

/* 13x13 house sprite, stride 2 bytes per row, MSB-first like kso_blit_mask. */
static const uint8_t HOUSE[13 * 2] = {
    0x02, 0x00,   /* apex            */
    0x06, 0x00,   /* roof            */
    0x0f, 0x80,
    0x1f, 0xc0,
    0x3f, 0xe0,
    0x7f, 0xf0,
    0xff, 0xf8,   /* roof base       */
    0x7f, 0xf0,   /* walls           */
    0x7f, 0xf0,
    0x78, 0xf0,   /* walls + door    */
    0x78, 0xf0,
    0x78, 0xf0,
    0x78, 0xf0
};

/* Eased shear staircase: targets {0, 40, -40, 63} change every slot
 * (800-1600 ms, wpm quickens the slot, always a 100 ms multiple); the value
 * travels with ease-in-out over SHEAR_MOVE_MS after a 100 ms anticipation
 * counter-move, then holds. */
static int shear_at(uint32_t now_ms, uint8_t wpm) {
    static const int TGT[4] = { 0, 40, -40, 63 };
    int slot_ms = 1600 - 400 * ((int)wpm / 32);
    if (slot_ms < 800) slot_ms = 800;
    uint32_t slot = now_ms / (uint32_t)slot_ms;
    uint32_t t_sh = now_ms % (uint32_t)slot_ms;
    int cur = TGT[slot % 4u];
    int prev = TGT[(slot + 3u) % 4u];
    if (t_sh < 100u) {
        /* anticipation: counter-move up to 4 units away from the target,
         * easing back to the previous value exactly as the move begins */
        int dir = (cur >= prev) ? -1 : 1;
        int back = (4 * (256 - ease_in((int)(t_sh * 256u / 100u)))) / 256;
        return prev + dir * back;
    }
    if (t_sh < 100u + SHEAR_MOVE_MS) {
        int prog = (int)((t_sh - 100u) * 256u / SHEAR_MOVE_MS);
        return prev + ((cur - prev) * ease_in_out(prog)) / 256;
    }
    return cur;
}

/* M(t) = R(ph) * [[1, k], [0, 1]] in 1/127 units. */
static void matrix_at(uint32_t now_ms, uint8_t wpm,
                      int *ma, int *mb, int *mc, int *md) {
    uint32_t ph = now_ms / 100u;              /* one turn per 3200 ms */
    int sa = kso_sin32(ph);
    int ca = kso_sin32(ph + 8u);                /* cos(ph) */
    int sh = shear_at(now_ms, wpm);
    *ma = ca;
    *mb = (ca * sh) / 127 - sa;
    *mc = sa;
    *md = (sa * sh) / 127 + ca;
}

/* Map lattice point (x, y) through M(t) onto screen around (cx, cy). */
static void map2(int ma, int mb, int mc, int md, int x, int y,
                 int cx, int cy, int div, int scale, int *ox, int *oy) {
    *ox = cx + scale * (ma * x + mb * y) / div;
    *oy = cy + scale * (mc * x + md * y) / div;
}

/* Zero-padded three-digit counter, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* Signed value in a fixed 4-char field: "  71", " -71", "-190". */
static void fmt4(char *o, int v) {
    if (v > 999) v = 999;
    if (v < -999) v = -999;
    int neg = v < 0;
    int m = neg ? -v : v;
    int h = m / 100, t = (m / 10) % 10, u = m % 10;
    o[0] = neg ? '-' : ' ';
    o[1] = h ? (char)('0' + h) : ' ';
    o[2] = (h || t) ? (char)('0' + t) : ' ';
    o[3] = (char)('0' + u);
}

/* One matrix row as text: "[" entry entry "]", 10 chars + NUL. */
static void mat_row(char *o, int v0, int v1) {
    o[0] = '[';
    fmt4(o + 1, v0);
    fmt4(o + 5, v1);
    o[9] = ']';
    o[10] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int ma, mb, mc, md, pma, pmb, pmc, pmd;
    matrix_at(t, s->wpm, &ma, &mb, &mc, &md);
    matrix_at(t - 100u, s->wpm, &pma, &pmb, &pmc, &pmd);   /* 100 ms lag */

    kso_draw_text_centered(c, 32, 2, "GRID 8X8", true);
    kso_rect(c, 2, 26, 60, 64, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(t / 200u) * 4) / 127;
    px_fade(c, 2, 26, clevel);
    px_fade(c, 61, 26, clevel);
    px_fade(c, 2, 89, clevel);
    px_fade(c, 61, 89, clevel);

    /* every grid line: a polyline through its 8 mapped lattice points */
    for (int i = 0; i < GRID_N; i++) {
        int g = GC[i];
        int px = 0, py = 0;
        for (int k = 0; k < GRID_N; k++) {          /* horizontal line */
            int sx, sy;
            map2(ma, mb, mc, md, GC[k], g, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &sx, &sy);
            if (k > 0) kso_line(c, px, py, sx, sy, true);
            px = sx; py = sy;
        }
        px = 0; py = 0;
        for (int k = 0; k < GRID_N; k++) {          /* vertical line */
            int sx, sy;
            map2(ma, mb, mc, md, g, GC[k], LEFT_CX, LEFT_CY, LEFT_DIV, 1, &sx, &sy);
            if (k > 0) kso_line(c, px, py, sx, sy, true);
            px = sx; py = sy;
        }
    }

    /* transformed basis vectors e1, e2 drawn as 2 px arrows from origin;
     * follow-through: Bayer ghost dots at their position 100 ms ago */
    int ex, ey, gx, gy;
    map2(ma, mb, mc, md, 21, 0, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &ex, &ey);
    kso_line(c, LEFT_CX, LEFT_CY, ex, ey, true);
    kso_line(c, LEFT_CX, LEFT_CY + 1, ex, ey + 1, true);
    kso_fill_circle(c, ex, ey, 1, true);
    map2(pma, pmb, pmc, pmd, 21, 0, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &gx, &gy);
    px_fade(c, gx, gy, 6);
    map2(ma, mb, mc, md, 0, 21, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &ex, &ey);
    kso_line(c, LEFT_CX, LEFT_CY, ex, ey, true);
    kso_line(c, LEFT_CX + 1, LEFT_CY, ex + 1, ey, true);
    kso_fill_circle(c, ex, ey, 1, true);
    map2(pma, pmb, pmc, pmd, 0, 21, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &gx, &gy);
    px_fade(c, gx, gy, 6);
    kso_fill_circle(c, LEFT_CX, LEFT_CY, 1, true);

    kso_draw_text_centered(c, 32, 98, "ROT+SHEAR", true);
    kso_hline(c, 4, 108, 56, true);
    /* follow-through: the ANG readout lags 100 ms behind the rotation */
    uint32_t deg = (((t - 100u) / 100u) % 32u) * 45u / 4u;
    char n[4];
    dec3(n, deg);
    kso_draw_text(c, 4, 116, "ANG", true);
    kso_draw_text(c, 28, 116, n, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int ma, mb, mc, md, pma, pmb, pmc, pmd;
    matrix_at(t, s->wpm, &ma, &mb, &mc, &md);
    matrix_at(t - 100u, s->wpm, &pma, &pmb, &pmc, &pmd);

    kso_draw_text_centered(c, 32, 2, "M(t)", true);
    kso_rect(c, 1, 11, 62, 26, true);
    char r0[11], r1[11];
    mat_row(r0, ma, mb);            /* current row */
    mat_row(r1, pmc, pmd);          /* staggered: row 2 settles 100 ms later */
    kso_draw_text_centered(c, 32, 14, r0, true);
    kso_draw_text_centered(c, 32, 24, r1, true);

    kso_draw_text_centered(c, 32, 39, "HOUSE", true);
    kso_rect(c, 2, 46, 60, 62, true);
    /* TEXTURE: house-frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(t / 200u + 8u) * 4) / 127;
    px_fade(c, 2, 46, clevel);
    px_fade(c, 61, 46, clevel);
    px_fade(c, 2, 107, clevel);
    px_fade(c, 61, 107, clevel);

    /* every set sprite pixel mapped through M(t - 100 ms): the house trails
     * the left grid by one frame (follow-through), drawn as 2x2 */
    for (int j = 0; j < 13; j++) {
        for (int i = 0; i < 13; i++) {
            if (HOUSE[j * 2 + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) {
                int sx, sy;
                map2(pma, pmb, pmc, pmd, i - 6, j - 6,
                     SPR_CX, SPR_CY, SPR_DIV, SPR_SCALE, &sx, &sy);
                kso_fill_rect(c, sx - 1, sy - 1, 2, 2, true);
            }
        }
    }

    kso_hline(c, 4, 112, 56, true);
    char n[4];
    dec3(n, s->wpm);
    kso_draw_text(c, 4, 118, "WPM", true);
    kso_draw_text(c, 28, 118, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
