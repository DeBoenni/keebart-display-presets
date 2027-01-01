// Animation: balanced
/*
 * PoC 78 — "Encoder Dial" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the needle eases to each new value and then holds still.
 * Detent ticks and the radial needle follow the spoke / orbit pattern of
 * TurtleAnimations legacy/starburst_orbit.py, quantized onto the 64-slot
 * integer ring (270 degrees = 48 slots, min at 225 deg).
 *
 * Left:  270-degree dial arc with ten detent ticks, needle at (L+R) % 100.
 * Right: value at 2x, min/max/angle rows, raw press count, wrap hint.
 *
 * Motion: ease-in-out for the needle reposition (a move that stays on
 *         screen), ease-out for the bead fill; no stray linear motion.
 *         Hero:    the needle — on each value change it counter-rotates one
 *                  slot for 100 ms (anticipation), then eases to the new
 *                  slot over 300 ms along the shortest path around the ring
 *                  (sub-slot precision via fixed-point interpolation).
 *         Support: the filled beads — they follow through 100 ms after the
 *                  needle lands, easing over 300 ms, with the boundary bead
 *                  Bayer-fading in at the fractional fill edge; the big
 *                  value on the right switches when the needle lands and
 *                  the ANGLE row rides the needle continuously.
 *         Texture: none — the dial holds still between turns (restraint).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CX 32
#define CY 62
#define R_OUT 27
#define R_IN 22
#define ARC0 40      /* slot of value 0: 225 deg clockwise from top */
#define ARC_N 48     /* 270 deg of arc = 48 slots */

#define ENC_ANTIC_MS  100u
#define ENC_MOVE_MS   300u
#define ENC_BEAD_DELAY_MS 500u  /* follow-through: 100 ms after needle lands */
#define ENC_BEAD_MS   300u
#define ENC_VAL_MS    500u      /* big value switches when the needle lands */

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Symmetric ease-in-out built on the half-sine. Maps [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
}

/* Sine for one of 64 slots, interpolated from the 32-step table. */
static int sin64(uint32_t slot) {
    int a = kso_sin32(slot >> 1);
    int b = kso_sin32((slot >> 1) + 1u);
    return a + ((b - a) * (int)(slot & 1u)) / 2;
}

/* Point on the ring at slot k, counting clockwise from twelve o'clock. */
static void ring_point(int k, int r, int *out_x, int *out_y) {
    uint32_t a = (80u - (uint32_t)k) & 63u;   /* slot 0 sits at the top */
    int si = sin64(a);
    int co = sin64((a + 16u) & 63u);
    *out_x = CX + co * r / 127;
    *out_y = CY - si * r / 127;
}

/* Point on the ring at a fixed-point slot (1/256 slot units), lerped between
 * the two neighbouring integer slots so the needle moves sub-slot smoothly. */
static void ring_point_f(int k256, int r, int *out_x, int *out_y) {
    int k = (int)((unsigned)(k256 >> 8) & 63u);
    int f = k256 & 255;
    int x0, y0, x1, y1;
    ring_point(k, r, &x0, &y0);
    ring_point((k + 1) & 63, r, &x1, &y1);
    *out_x = x0 + (x1 - x0) * f / 256;
    *out_y = y0 + (y1 - y0) * f / 256;
}

/* Filled bead gated through the Bayer dither so the boundary bead can fade. */
static void bead_fade(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r && fade_hit(cx + dx, cy + dy, level)) {
                kso_px(c, cx + dx, cy + dy, true);
            }
        }
    }
}

/* Decimal text for v without leading zeros; returns the length. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* Label on the left, number flush right, one line. */
static void row_value(kso_canvas_t *c, int y, const char *label, uint32_t v) {
    char num[12];
    fmt_u32(num, v);
    kso_draw_text(c, 3, y, label, true);
    kso_draw_text(c, 61 - kso_text_width(num), y, num, true);
}

/* One 5x7 glyph at 2x: ten pixels wide, fourteen tall. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* 2x text centered on cx; the 2x width is exactly 2 * kso_text_width(text). */
static void big_text(kso_canvas_t *c, int cx, int y, const char *text) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) big_glyph(c, x + i * 12, y, text[i]);
}

/* Needle track in 1/256-slot fixed point: 100 ms counter-rotation
 * (anticipation), then a 300 ms ease-in-out along the shortest path. */
static struct {
    int from256;
    int target256;
    int shown256;
    uint32_t ms;
    uint8_t primed;
} ndl;

static int needle_eased(const kso_state_t *s, int target256) {
    if (ndl.primed == 0u || ndl.target256 != target256) {
        ndl.from256 = ndl.primed ? ndl.shown256 : target256;
        ndl.target256 = target256;
        ndl.ms = s->now_ms;
        ndl.primed = 1u;
    }
    int delta = ndl.target256 - ndl.from256;
    while (delta > 32 * 256) delta -= 64 * 256;
    while (delta < -32 * 256) delta += 64 * 256;
    int dir = (delta > 0) ? 1 : (delta < 0 ? -1 : 0);
    int start = ndl.from256 - dir * 256;   /* anticipation counter-rotate */
    int target_w = ndl.from256 + delta;     /* shortest-path target */
    uint32_t age = s->now_ms - ndl.ms;
    int shown;
    if (age < ENC_ANTIC_MS) {
        shown = start;
    } else {
        uint32_t t = age - ENC_ANTIC_MS;
        if (t > ENC_MOVE_MS) t = ENC_MOVE_MS;
        int p = ease_in_out((int)(t * 256u / ENC_MOVE_MS));
        shown = start + (target_w - start) * p / 256;
    }
    ndl.shown256 = shown;
    return shown;
}

/* Bead fill track: holds until 100 ms after the needle lands, then eases
 * over 300 ms (follow-through). Fixed point: filled slots * 256. */
static struct {
    int from256;
    int target256;
    int shown256;
    uint32_t ms;
    uint8_t primed;
} beads;

static int beads_eased(const kso_state_t *s, int target256) {
    if (beads.primed == 0u || beads.target256 != target256) {
        beads.from256 = beads.primed ? beads.shown256 : target256;
        beads.target256 = target256;
        beads.ms = s->now_ms;
        beads.primed = 1u;
    }
    uint32_t age = s->now_ms - beads.ms;
    int shown = beads.from256;
    if (age >= ENC_BEAD_DELAY_MS) {
        uint32_t t = age - ENC_BEAD_DELAY_MS;
        if (t > ENC_BEAD_MS) t = ENC_BEAD_MS;
        int p = ease_out((int)(t * 256u / ENC_BEAD_MS));
        shown = beads.from256 + (beads.target256 - beads.from256) * p / 256;
    }
    beads.shown256 = shown;
    return shown;
}

/* Big-value clock: the readout switches when the needle lands. */
static struct {
    uint32_t cur;
    uint32_t prev;
    uint32_t ms;
    uint8_t primed;
} val;

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t value = (s->left_presses + s->right_presses) % 100u;
    int filled = (int)((value * (uint32_t)ARC_N) / 100u);
    int vslot = (int)((ARC0 + (value * (uint32_t)ARC_N) / 100u) & 63u);
    int shown256 = needle_eased(s, vslot * 256);
    int filled256 = beads_eased(s, filled * 256);

    kso_draw_text_centered(c, 32, 2, "ENCODER", true);
    kso_hline(c, 2, 11, 60, true);

    /* arc track: filled beads up to the eased fill, dotted rim after,
     * detents every 5 slots; the boundary bead Bayer-fades at the edge */
    for (int k = 0; k < ARC_N; k++) {
        int slot = (ARC0 + k) & 63;
        int x, y, xi, yi;
        if (k < filled256 / 256) {
            ring_point(slot, (R_IN + R_OUT) / 2, &x, &y);
            kso_fill_circle(c, x, y, (R_OUT - R_IN) / 2, true);
            continue;
        }
        if (k == filled256 / 256 && (filled256 & 255) > 0) {
            ring_point(slot, (R_IN + R_OUT) / 2, &x, &y);
            bead_fade(c, x, y, (R_OUT - R_IN) / 2, ((filled256 & 255) * 16) / 256);
            continue;
        }
        ring_point(slot, R_OUT, &x, &y);
        ring_point(slot, R_OUT - 1, &xi, &yi);
        kso_line(c, xi, yi, x, y, true);
        if (k % 5 == 0) {
            ring_point(slot, R_IN, &xi, &yi);
            kso_line(c, xi, yi, x, y, true);
        }
    }

    /* needle with counterweight and hub, at sub-slot precision */
    int nx, ny, bx, by;
    ring_point_f(shown256, R_OUT - 4, &nx, &ny);
    kso_line(c, CX, CY, nx, ny, true);
    kso_fill_circle(c, nx, ny, 2, true);
    ring_point_f(shown256 + 32 * 256, 7, &bx, &by);
    kso_line(c, CX, CY, bx, by, true);
    kso_fill_circle(c, CX, CY, 3, true);

    kso_draw_text(c, 8, 98, "0", true);
    kso_draw_text(c, 52, 98, "99", true);
    kso_draw_text_centered(c, 32, 112, "0-99", true);
    kso_draw_text_centered(c, 32, 120, "10 DET", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t raw = s->left_presses + s->right_presses;
    uint32_t value = raw % 100u;

    /* Follow-through: the big value holds the previous reading until the
     * needle has landed (500 ms after the change). */
    if (val.primed == 0u || val.cur != value) {
        val.prev = val.primed ? val.cur : value;
        val.cur = value;
        val.ms = s->now_ms;
        val.primed = 1u;
    }
    uint32_t shown_value = (s->now_ms - val.ms) >= ENC_VAL_MS ? val.cur : val.prev;

    /* ANGLE rides the eased needle position continuously. */
    int k_arc = (int)((unsigned)((ndl.shown256 >> 8) - ARC0) & 63u);
    if (k_arc > ARC_N) k_arc = ARC_N;
    uint32_t angle = 225u + (uint32_t)k_arc * 270u / (uint32_t)ARC_N;

    kso_draw_text_centered(c, 32, 2, "VALUE", true);
    char num[12];
    fmt_u32(num, shown_value);
    big_text(c, 32, 14, num);
    kso_hline(c, 2, 32, 60, true);

    row_value(c, 40, "MIN", 0u);
    row_value(c, 52, "MAX", 99u);
    row_value(c, 64, "ANGLE", angle);
    kso_hline(c, 2, 76, 60, true);
    row_value(c, 82, "RAW", raw);
    row_value(c, 94, "DET", 10u);

    kso_draw_text_centered(c, 32, 106, "WRAPS AT 100", true);
    kso_draw_text_centered(c, 32, 118, "270 DEG ARC", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
