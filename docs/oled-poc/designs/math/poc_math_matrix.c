// Animation: always
/*
 * PoC 914 - "Math Matrix" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a manim-style 2x2 matrix transform, pure arithmetic on
 * now_ms. M(t) = R(t) * Sh(k) with R the 32-step rotation (a=d=cos, b=-sin,
 * c=sin from kso_sin32, cos(p)=kso_sin32(p+8)) and Sh a slow shear whose
 * clock speeds up while typing (wpm drives intensity only, never layout).
 * Entries are integers in [-190,190]; a point p maps as
 * x' = (a*x + b*y)/127, y' = (c*x + d*y)/127.
 *
 * Left:  an 8x8 lattice of grid lines; every lattice point is mapped through
 *        M(t) and each grid line is redrawn as a warped polyline, with the
 *        transformed basis vectors e1, e2 drawn from the origin.
 * Right: a fixed 13x13 house sprite (row-major MSB-first mask, the layout
 *        kso_blit_mask uses) with every set pixel mapped through the same
 *        M(t) at 2x, plus the matrix printed as signed entries like
 *        "[  71  -71]" under the label "M(t)".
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

/* M(t) = R(ph) * [[1, k], [0, 1]] in 1/127 units; wpm only speeds the shear. */
static void matrix_at(const kso_state_t *s, int *ma, int *mb, int *mc, int *md) {
    uint32_t ph = s->now_ms / 90u;              /* one turn per 2880 ms */
    int clock = 400 - (int)s->wpm * 3;
    if (clock < 120) clock = 120;               /* guard: never 0 */
    uint32_t psh = s->now_ms / (uint32_t)clock;
    int sa = kso_sin32(ph);
    int ca = kso_sin32(ph + 8u);                /* cos(ph) */
    int sh = kso_sin32(psh) / 2;                /* shear in [-63, 63] */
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
    int ma, mb, mc, md;
    matrix_at(s, &ma, &mb, &mc, &md);

    kso_draw_text_centered(c, 32, 2, "GRID 8X8", true);
    kso_rect(c, 2, 26, 60, 64, true);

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

    /* transformed basis vectors e1, e2 drawn as 2 px arrows from origin */
    int ex, ey;
    map2(ma, mb, mc, md, 21, 0, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &ex, &ey);
    kso_line(c, LEFT_CX, LEFT_CY, ex, ey, true);
    kso_line(c, LEFT_CX, LEFT_CY + 1, ex, ey + 1, true);
    kso_fill_circle(c, ex, ey, 1, true);
    map2(ma, mb, mc, md, 0, 21, LEFT_CX, LEFT_CY, LEFT_DIV, 1, &ex, &ey);
    kso_line(c, LEFT_CX, LEFT_CY, ex, ey, true);
    kso_line(c, LEFT_CX + 1, LEFT_CY, ex + 1, ey, true);
    kso_fill_circle(c, ex, ey, 1, true);
    kso_fill_circle(c, LEFT_CX, LEFT_CY, 1, true);

    kso_draw_text_centered(c, 32, 98, "ROT+SHEAR", true);
    kso_hline(c, 4, 108, 56, true);
    uint32_t ph = s->now_ms / 90u;
    uint32_t deg = (ph % 32u) * 45u / 4u;           /* spin degrees, 0..348 */
    char n[4];
    dec3(n, deg);
    kso_draw_text(c, 4, 116, "ANG", true);
    kso_draw_text(c, 28, 116, n, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int ma, mb, mc, md;
    matrix_at(s, &ma, &mb, &mc, &md);

    kso_draw_text_centered(c, 32, 2, "M(t)", true);
    kso_rect(c, 1, 11, 62, 26, true);
    char r0[11], r1[11];
    mat_row(r0, ma, mb);
    mat_row(r1, mc, md);
    kso_draw_text_centered(c, 32, 14, r0, true);
    kso_draw_text_centered(c, 32, 24, r1, true);

    kso_draw_text_centered(c, 32, 39, "HOUSE", true);
    kso_rect(c, 2, 46, 60, 62, true);

    /* every set sprite pixel mapped through the same M(t), drawn as 2x2 */
    for (int j = 0; j < 13; j++) {
        for (int i = 0; i < 13; i++) {
            if (HOUSE[j * 2 + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) {
                int sx, sy;
                map2(ma, mb, mc, md, i - 6, j - 6,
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
