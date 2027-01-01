// Animation: always
/*
 * PoC 60 — "Kaleidoscope" (OLED 64x128, Sofle Choc Pro).
 *
 * 8-fold mirrored mandala: one dot on a Lissajous path with a short trail
 * is folded across the four axes (4 rotations x mirror = 8 images, the
 * dihedral group D4) using plain integer swaps. The dot path phases come
 * from now_ms via kso_sin32, so every frame is deterministic.
 *
 * Left:  full mandala — spokes, outer ring, 8 mirrored dot+trail images.
 * Right: a single rotating wedge with its arc, the raw dot + trail, the
 *        symmetry count and the dot's live X/Y coordinates.
 *
 * Motion: path clocks quantized to 100 ms (dot advances 3:2 phase steps
 * per frame — a 3:2 Lissajous; spokes 400 ms, wedge 300 ms per step).
 * Hero: the head dot and its 8 mirrored images. Support: spokes, wedge,
 * readouts. Texture: outer ring. Follow-through: the trail is now a
 * Bayer-dithered comet fade (levels 12/8/5/3 for the 4 trailing dots)
 * instead of solid dots. Anticipation + follow-through on the hero: every
 * 2000 ms the head dot shrinks to r=1 for 100 ms (wind-up), then pops with
 * ease-out-back — overshooting to r=3 before settling back to r=2. One
 * heartbeat per 2 s is the single "wow" moment (restraint).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define KAL_CX 32
#define KAL_CY 60

/* Midpoint circle outline (the SDK only ships a filled circle). */
static void circle_o(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    if (r <= 0) { kso_px(c, cx, cy, on); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        kso_px(c, cx + x, cy + y, on); kso_px(c, cx + y, cy + x, on);
        kso_px(c, cx - y, cy + x, on); kso_px(c, cx - x, cy + y, on);
        kso_px(c, cx - x, cy - y, on); kso_px(c, cx - y, cy - x, on);
        kso_px(c, cx + y, cy - x, on); kso_px(c, cx + x, cy - y, on);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Filled dot at Bayer density `level` (16 = solid) — dithered trail dots. */
static void dot_d(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r) kmo_plot(c, cx + dx, cy + dy, level);
        }
    }
}

/* The 8 kaleidoscope folds: 4 rotations of (x,y), then of the mirror (y,x). */
static void fold8(int x, int y, int k, int *ox, int *oy) {
    if (k >= 4) { int t = x; x = y; y = t; k -= 4; }
    switch (k) {
        case 0:  *ox = x;  *oy = y;  break;
        case 1:  *ox = -y; *oy = x;  break;
        case 2:  *ox = -x; *oy = -y; break;
        default: *ox = y;  *oy = -x; break;
    }
}

/* Dot position `back` trail steps in the past (wrap-safe uint32 math).
 * Quantized: 3 phase steps per 100 ms frame on x, 2 on y (3:2 Lissajous). */
static void dot_pos(uint32_t now, uint32_t back, int *px, int *py) {
    uint32_t f = now / 100u;
    uint32_t a = f * 3u - back;
    uint32_t b = f * 2u + 11u - back;
    *px = 22 * kso_sin32(a) / 127;
    *py = 16 * kso_sin32(b + 8u) / 127;
}

/* Hero dot heartbeat every 2000 ms: 100 ms anticipation shrink to r=1,
 * then an ease-out-back pop that overshoots to r=3 and settles at r=2. */
static int head_radius(uint32_t now) {
    uint32_t beat = now % 2000u;
    if (beat < 100u) return 1;                                    /* wind-up */
    if (beat < 300u) return kmo_ease_out_back(beat - 100u, 200u) > 1000 ? 3 : 2;
    return 2;
}

/* Bayer comet-fade levels for trail steps 0..4 (0 = head, solid). */
static const int KAL_TRAIL_LEVEL[5] = {16, 12, 8, 5, 3};

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t spin = (s->now_ms / 400u) & 31u;         /* spokes drift slowly */
    for (int k = 0; k < 4; k++) {
        uint32_t ph = spin + (uint32_t)k * 8u;
        int dx = 28 * kso_sin32(ph + 8u) / 127;
        int dy = 28 * kso_sin32(ph) / 127;
        kso_line(c, KAL_CX - dx, KAL_CY - dy, KAL_CX + dx, KAL_CY + dy, true);
    }
    circle_o(c, KAL_CX, KAL_CY, 29, true);
    int hr = head_radius(s->now_ms);
    for (int t = 4; t >= 0; t--) {                     /* trail then head */
        int px, py;
        dot_pos(s->now_ms, (uint32_t)t, &px, &py);
        int rad = (t == 0) ? hr : 1;
        int level = KAL_TRAIL_LEVEL[t];
        for (int k = 0; k < 8; k++) {
            int fx, fy;
            fold8(px, py, k, &fx, &fy);
            if (t == 0) kso_fill_circle(c, KAL_CX + fx, KAL_CY + fy, rad, true);
            else dot_d(c, KAL_CX + fx, KAL_CY + fy, rad, level);
        }
    }
    kso_fill_circle(c, KAL_CX, KAL_CY, 2, true);
    kso_draw_text_centered(c, 32, 2, "KALEIDO", true);
    kso_draw_text_centered(c, 32, 118, "8-FOLD", true);
}

/* "-22".." 22" style signed 2-digit field, 3 chars + nul. */
static void fmt_xy(char *buf, int v) {
    char sign = ' ';
    if (v < 0) { sign = '-'; v = -v; }
    buf[0] = sign;
    buf[1] = (char)('0' + (unsigned)(v / 10) % 10u);
    buf[2] = (char)('0' + (unsigned)v % 10u);
    buf[3] = '\0';
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t wb = (s->now_ms / 300u) & 31u;           /* wedge slowly rotates */
    for (int d = -2; d <= 2; d += 4) {                /* rays at +-22.5 deg */
        uint32_t ph = wb + (uint32_t)d;
        int ex = KAL_CX + 26 * kso_sin32(ph + 8u) / 127;
        int ey = KAL_CY + 26 * kso_sin32(ph) / 127;
        kso_line(c, KAL_CX, KAL_CY, ex, ey, true);
    }
    int px = 0, py = 0;                               /* arc across the wedge */
    for (int d = -2; d <= 2; d++) {
        uint32_t ph = wb + (uint32_t)d;
        int x = KAL_CX + 26 * kso_sin32(ph + 8u) / 127;
        int y = KAL_CY + 26 * kso_sin32(ph) / 127;
        if (d > -2) kso_line(c, px, py, x, y, true);
        px = x; py = y;
    }
    int hr = head_radius(s->now_ms);
    for (int t = 4; t >= 0; t--) {                     /* raw dot + trail */
        int dx, dy;
        dot_pos(s->now_ms, (uint32_t)t, &dx, &dy);
        if (t == 0) kso_fill_circle(c, KAL_CX + dx, KAL_CY + dy, hr, true);
        else dot_d(c, KAL_CX + dx, KAL_CY + dy, 1, KAL_TRAIL_LEVEL[t]);
    }
    int dx, dy;
    dot_pos(s->now_ms, 0u, &dx, &dy);
    char bx[4], by[4], line[10];
    fmt_xy(bx, dx);
    fmt_xy(by, dy);
    line[0] = 'X'; line[1] = bx[0]; line[2] = bx[1]; line[3] = bx[2];
    line[4] = ' '; line[5] = 'Y'; line[6] = by[0]; line[7] = by[1];
    line[8] = by[2]; line[9] = '\0';
    kso_draw_text_centered(c, 32, 2, "WEDGE", true);
    kso_draw_text_centered(c, 32, 108, line, true);
    kso_draw_text_centered(c, 32, 118, "SYM 8", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
