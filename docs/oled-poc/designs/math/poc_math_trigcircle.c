// Animation: balanced
/*
 * PoC 927 - "Trig Circle" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a modest redraw cadence while awake. A unit-circle trig
 * lesson driven entirely by now_ms: the angle sweeps one full turn per
 * 6400 ms with ease-in-out (slow start, fast middle, gentle stop), then
 * holds 200 ms at the top of the turn, so every frame is pure integer
 * arithmetic on now_ms and the same (state, now_ms) always yields the same
 * picture.
 *
 * Left:  unit circle r=24 mid-field with the radius to the point at theta,
 *        dashed projections onto the x-axis (cos) and the y-axis (sin), the
 *        tangent segment at (r,0) for tan, and SIN/COS/TAN labels at the
 *        projection feet.
 * Right: numeric readout - SIN/COS in milli as signed 3-char strings
 *        (kso_sin32 * 100 / 127), TAN = sin*100/cos guarded at cos==0,
 *        DEG nnn from the 32-step angle, magnitude bars, and a phase rail
 *        with a travelling dot.
 *
 * Motion: the angle itself is the HERO and is eased — ease-in-out over the
 *   6400 ms turn plus a 200 ms hold (hold discipline) instead of robotic
 *   160 ms step jumps; the point rides the circle arc by construction.
 *   ANTICIPATION: during the last 100 ms of the hold the radius shortens
 *   1 px before the turn restarts. FOLLOW-THROUGH: the DEG readout lags
 *   100 ms behind the point. SUPPORT stagger: the SIN/COS/TAN readout rows
 *   re-reveal 100 ms apart at each turn start, each with a 200 ms Bayer
 *   text fade-in. TEXTURE: the phase-rail quarter ticks breathe through
 *   Bayer on a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define TC_CX      30
#define TC_CY      58
#define TC_R       24
#define TURN_MS    6400u   /* eased turn duration */
#define HOLD_MS    200u    /* hold at the top of the turn */
#define CYCLE_MS   (TURN_MS + HOLD_MS)

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels.
 * Easing is interpolated between table entries (smooth at 10 fps). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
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

/* Eased angle phase (0..32) at cycle time cyc. */
static int phase_at(uint32_t cyc) {
    int prog = (cyc < TURN_MS) ? (int)(cyc * 256u / TURN_MS) : 256;
    return (ease_in_out(prog) * 32) / 256;
}

/* Row reveal level: -1 = hidden, 0..16 = Bayer fade-in over 200 ms after
 * the row's stagger time (reads at 10 fps). */
static int row_level(uint32_t cyc, uint32_t rev) {
    if (cyc < rev) return -1;
    uint32_t d = cyc - rev;
    if (d < 200u) return (ease_out((int)(d * 256u / 200u)) * 16) / 256;
    return 16;
}

static int tc_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Circle outline: widest chord endpoint per row, no sqrt needed. */
static void tc_circle(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = r;
        while (dx > 0 && dx * dx + dy * dy > r * r) dx--;
        kso_px(c, cx + dx, cy + dy, true);
        kso_px(c, cx - dx, cy + dy, true);
    }
}

static void tc_dash_h(kso_canvas_t *c, int x0, int x1, int y) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    for (int x = x0; x <= x1; x += 3) kso_px(c, x, y, true);
}

static void tc_dash_v(kso_canvas_t *c, int x, int y0, int y1) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y <= y1; y += 3) kso_px(c, x, y, true);
}

static void tc_seg_h(kso_canvas_t *c, int x0, int x1, int y) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    kso_hline(c, x0, y, x1 - x0 + 1, true);
}

static void tc_seg_v(kso_canvas_t *c, int x, int y0, int y1) {
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    kso_vline(c, x, y0, y1 - y0 + 1, true);
}

/* Signed 3-char milli readout: sign + two digits, clamped to [-99, 99]. */
static void tc_milli3(char *out, int v) {
    v = tc_clamp(v, -99, 99);
    int a = v < 0 ? -v : v;
    out[0] = v < 0 ? '-' : '+';
    out[1] = (char)('0' + a / 10);
    out[2] = (char)('0' + a % 10);
    out[3] = '\0';
}

/* Zero-padded three digits, wraps at 1000. */
static void tc_dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* One readout row: name, 3-char value, and a magnitude bar (0..56 px).
 * level < 16 fades the text through Bayer (staggered row reveal). */
static void tc_row(kso_canvas_t *c, int y, const char *name, const char *val,
                   int abs_milli, int level) {
    int a = abs_milli > 100 ? 100 : abs_milli;
    if (level >= 16) {
        kso_draw_text(c, 4, y, name, true);
        kso_draw_text(c, 34, y, val, true);
    } else {
        draw_text_fade(c, 4, y, name, level);
        draw_text_fade(c, 34, y, val, level);
    }
    kso_fill_rect(c, 4, y + 10, a * 56 / 100, 3, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    int ph = phase_at(cyc);
    /* anticipation: the radius shortens 1 px during the last 100 ms of the
     * hold, before the turn restarts */
    int r_eff = (cyc >= CYCLE_MS - 100u) ? TC_R - 1 : TC_R;
    int sn = kso_sin32((uint32_t)ph);        /* sin(theta), screen y up */
    int cs = kso_sin32((uint32_t)ph + 8u);  /* cos(theta) */

    int px = TC_CX + (r_eff * cs) / 127;     /* point on the circle */
    int py = TC_CY - (r_eff * sn) / 127;

    kso_draw_text_centered(c, 32, 2, "CIRCLE", true);
    tc_circle(c, TC_CX, TC_CY, TC_R);
    tc_dash_h(c, 4, 60, TC_CY);                          /* x-axis */
    tc_dash_v(c, TC_CX, TC_CY - TC_R - 4, TC_CY + TC_R + 4); /* y-axis */

    /* theta arc of radius 6, one dot per phase step up to ph */
    for (int k = 0; k <= ph; k++) {
        int ax = TC_CX + (6 * kso_sin32((uint32_t)k + 8u)) / 127;
        int ay = TC_CY - (6 * kso_sin32((uint32_t)k)) / 127;
        kso_px(c, ax, ay, true);
    }

    kso_line(c, TC_CX, TC_CY, px, py, true);  /* radius */
    tc_dash_v(c, px, py, TC_CY);               /* projection to x-axis */
    tc_dash_h(c, TC_CX, px, py);                /* projection to y-axis */
    tc_seg_h(c, TC_CX, px, TC_CY);             /* cos segment on x-axis */
    tc_seg_v(c, TC_CX, TC_CY, py);             /* sin segment on y-axis */
    kso_fill_circle(c, TC_CX, TC_CY, 1, true);
    kso_fill_circle(c, px, py, 2, true);

    /* tangent line at (r,0): x = cx+r; tan segment from (r,0) along it */
    int tx = TC_CX + TC_R;
    tc_dash_v(c, tx, TC_CY - TC_R, TC_CY + TC_R);
    int ty;
    if (cs == 0) ty = sn >= 0 ? TC_CY - 200 : TC_CY + 200; /* tan undefined */
    else ty = TC_CY - (TC_R * sn) / cs;
    ty = tc_clamp(ty, TC_CY - TC_R - 6, TC_CY + TC_R + 6);
    tc_seg_v(c, tx, TC_CY, ty);
    kso_fill_circle(c, tx, TC_CY, 1, true);

    kso_draw_text(c, 2, tc_clamp(py - 3, 12, 118), "SIN", true);
    kso_draw_text(c, tc_clamp(px, 2, 44), TC_CY + 5, "COS", true);
    kso_draw_text(c, 42, 14, "TAN", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    int ph = phase_at(cyc);
    /* follow-through: the DEG readout lags 100 ms behind the point */
    int ph_lag = phase_at(cyc > 100u ? cyc - 100u : 0u);
    int sn = kso_sin32((uint32_t)ph);
    int cs = kso_sin32((uint32_t)ph + 8u);

    int s_milli = sn * 100 / 127;
    int c_milli = cs * 100 / 127;
    bool t_inf = (cs == 0);                 /* guard tan division */
    int t_milli = t_inf ? 0 : sn * 100 / cs;

    char v[4];
    int lvl;
    kso_draw_text_centered(c, 32, 2, "VALUES", true);

    /* SUPPORT stagger: rows re-reveal 100 ms apart at each turn start,
     * each with a 200 ms Bayer text fade-in */
    lvl = row_level(cyc, 100u);
    if (lvl >= 0) {
        tc_milli3(v, s_milli);
        tc_row(c, 18, "SIN", v, s_milli < 0 ? -s_milli : s_milli, lvl);
    }
    lvl = row_level(cyc, 200u);
    if (lvl >= 0) {
        tc_milli3(v, c_milli);
        tc_row(c, 38, "COS", v, c_milli < 0 ? -c_milli : c_milli, lvl);
    }
    lvl = row_level(cyc, 300u);
    if (lvl >= 0) {
        if (t_inf) {
            tc_row(c, 58, "TAN", "INF", 99, lvl);
        } else {
            tc_milli3(v, t_milli);
            tc_row(c, 58, "TAN", v, t_milli < 0 ? -t_milli : t_milli, lvl);
        }
    }

    kso_hline(c, 2, 80, 60, true);
    tc_dec3(v, (uint32_t)((ph_lag * 360) / 32));   /* degrees, 0..360 */
    kso_draw_text(c, 4, 88, "DEG", true);
    kso_draw_text(c, 28, 88, v, true);

    /* phase rail: full-turn line with quarter ticks and a moving dot;
     * TEXTURE: the ticks breathe through Bayer (6.4 s) */
    kso_draw_text(c, 4, 96, "PHASE", true);
    kso_hline(c, 4, 106, 56, true);
    int tlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    for (int k = 0; k <= 4; k++) {
        for (int j = 0; j < 5; j++) px_fade(c, 4 + k * 14, 104 + j, tlevel);
    }
    kso_fill_circle(c, 4 + (ph * 56) / 32, 106, 2, true);

    kso_draw_marquee_centered(c, 2, 60, 118, s->layer_name, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
