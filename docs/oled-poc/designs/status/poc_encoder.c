// Animation: events
/*
 * PoC 78 — "Encoder Dial" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven knob display: the needle only moves when the press counters
 * change the value. Detent ticks and the radial needle follow the spoke /
 * orbit pattern of TurtleAnimations legacy/starburst_orbit.py, quantized onto
 * the 64-slot integer ring (270 degrees = 48 slots, min at 225 deg).
 *
 * Left:  270-degree dial arc with ten detent ticks, needle at (L+R) % 100.
 * Right: value at 2x, min/max/angle rows, raw press count, wrap hint.
 */
#include "oled_canvas.h"

#define CX 32
#define CY 62
#define R_OUT 27
#define R_IN 22
#define ARC0 40      /* slot of value 0: 225 deg clockwise from top */
#define ARC_N 48     /* 270 deg of arc = 48 slots */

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t value = (s->left_presses + s->right_presses) % 100u;
    int filled = (int)((value * (uint32_t)ARC_N) / 100u);
    int vslot = (int)((ARC0 + (value * (uint32_t)ARC_N) / 100u) & 63u);

    kso_draw_text_centered(c, 32, 2, "ENCODER", true);
    kso_hline(c, 2, 11, 60, true);

    /* arc track: filled beads up to the value, dotted rim after, detents every 5 slots */
    for (int k = 0; k < ARC_N; k++) {
        int slot = (ARC0 + k) & 63;
        int x, y, xi, yi;
        if (k < filled) {
            ring_point(slot, (R_IN + R_OUT) / 2, &x, &y);
            kso_fill_circle(c, x, y, (R_OUT - R_IN) / 2, true);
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

    /* needle with counterweight and hub */
    int nx, ny, bx, by;
    ring_point(vslot, R_OUT - 4, &nx, &ny);
    kso_line(c, CX, CY, nx, ny, true);
    kso_fill_circle(c, nx, ny, 2, true);
    ring_point((vslot + 32) & 63, 7, &bx, &by);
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

    kso_draw_text_centered(c, 32, 2, "VALUE", true);
    char num[12];
    fmt_u32(num, value);
    big_text(c, 32, 14, num);
    kso_hline(c, 2, 32, 60, true);

    row_value(c, 40, "MIN", 0u);
    row_value(c, 52, "MAX", 99u);
    row_value(c, 64, "ANGLE", 225u + (value * 270u) / 100u);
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
