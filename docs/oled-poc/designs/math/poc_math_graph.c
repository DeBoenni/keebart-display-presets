// Animation: always
/*
 * PoC 918 — "Math Graph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a function plotter. Every ~2.5 s (from now_ms) the plotted
 * function f morphs among SIN (kso_sin32), SQR (sum of three odd harmonics
 * divided by 3), SAW (phase ramp) and ABS (|sin| stretched to full range),
 * and the curve scrolls horizontally with time. The pixel amplitude scales
 * with wpm. Every frame is pure integer arithmetic on (state, now_ms).
 *
 * Left:  cartesian field with axes and tick marks, y = f(x) drawn across
 *        all 64 px, plus a 4-pip morph indicator at the bottom.
 * Right: the numeric derivative f(x+1)-f(x) of the current function on its
 *        own zero-centred field, the function name, and an "AMP nn" readout.
 */
#include "oled_canvas.h"

#define MORPH_MS  2500u   /* one function per morph slot */
#define SCROLL_MS 40u     /* phase scroll: 40 ms per phase step */
#define AXIS_Y    57      /* left half: x-axis row */
#define DAXIS_Y   56      /* right half: zero line of the derivative */
#define D_SCALE   38      /* derivative half-height in px */

static const char *const FN_NAME[4] = { "SIN", "SQR", "SAW", "ABS" };

/* f(phase) for morph index idx, phase q in [0,31]; result in [-128,127]. */
static int fn_eval(int idx, int q) {
    switch (idx) {
    case 1:   /* SQR: three odd harmonics summed, divided by 3 */
        return (kso_sin32((uint32_t)q)
              + kso_sin32((uint32_t)(3 * q))
              + kso_sin32((uint32_t)(5 * q))) / 3;
    case 2:   /* SAW: phase ramp, wraps from +120 down to -128 */
        return q * 8 - 128;
    case 3: { /* ABS: |sin| stretched back to the full range */
        int s = kso_sin32((uint32_t)q);
        if (s < 0) s = -s;
        return s * 2 - 127;
    }
    default:  /* SIN */
        return kso_sin32((uint32_t)q);
    }
}

/* Pixel amplitude of the plot; wpm drives intensity, never the layout. */
static int amp_px(const kso_state_t *s) {
    int a = 8 + (int)s->wpm / 4;
    if (a > 44) a = 44;
    return a;
}

/* Axes plus tick marks for a field spanning x 0..63, y top..bot. */
static void field_axes(kso_canvas_t *c, int cy, int top, int bot) {
    kso_vline(c, 32, top, bot - top + 1, true);
    kso_hline(c, 0, cy, (int)KSO_WIDTH, true);
    for (int x = 8; x < (int)KSO_WIDTH; x += 8) kso_vline(c, x, cy - 2, 5, true);
    for (int y = top + 8; y < bot; y += 8) kso_hline(c, 30, y, 5, true);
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
    int idx = (int)((s->now_ms / MORPH_MS) % 4u);
    int t   = (int)((s->now_ms / SCROLL_MS) & 31u);
    int amp = amp_px(s);

    kso_draw_text_centered(c, 32, 1, "f(x)", true);
    field_axes(c, AXIS_Y, 10, 104);

    /* plot y = f(x) across all 64 px, connected column to column */
    int prev_y = AXIS_Y;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int q = (x + t) & 31;
        int f = fn_eval(idx, q);
        int y = AXIS_Y - (f * amp) / 127;
        if (x == 0) kso_px(c, 0, y, true);
        else kso_line(c, x - 1, prev_y, x, y, true);
        prev_y = y;
    }

    /* morph pips: one per function, the active one filled */
    for (int i = 0; i < 4; i++) {
        int x0 = 16 + i * 9;
        if (i == idx) kso_fill_rect(c, x0, 110, 6, 6, true);
        else kso_rect(c, x0, 110, 6, 6, true);
    }
    kso_draw_text_centered(c, 32, 120, "MORPH", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx = (int)((s->now_ms / MORPH_MS) % 4u);
    int t   = (int)((s->now_ms / SCROLL_MS) & 31u);
    int amp = amp_px(s);

    kso_draw_text_centered(c, 32, 1, FN_NAME[idx], true);
    field_axes(c, DAXIS_Y, 12, 100);

    /* numeric derivative d(x) = f(x+1) - f(x), plotted across 64 px */
    int prev_y = DAXIS_Y;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int q0 = (x + t) & 31;
        int q1 = (x + 1 + t) & 31;
        int d = fn_eval(idx, q1) - fn_eval(idx, q0);
        int y = DAXIS_Y - (d * D_SCALE) / 256;
        if (x == 0) kso_px(c, 0, y, true);
        else kso_line(c, x - 1, prev_y, x, y, true);
        prev_y = y;
    }

    kso_hline(c, 2, 104, 60, true);
    kso_draw_text_centered(c, 32, 108, "f'(x)", true);
    kso_draw_text(c, 4, 118, "AMP", true);
    draw_u32(c, 28, 118, (uint32_t)amp);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
