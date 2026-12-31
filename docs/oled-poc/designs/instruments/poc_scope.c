// Animation: balanced
/*
 * PoC 17 — "Oscilloscope" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after 60 s
 * and wake on input. The gain follows wpm but never falls below 2 px, so the
 * beam stays alive on an idle board. Every frame is a function of now_ms and
 * state alone. Inspired by TurtleAnimations interactive/lissajous_controller.py
 * (per-key Lissajous traces on an oscilloscope-style grid).
 *
 * Left:  an 8 px graticule, a two-harmonic trace, a trigger arrow on the left
 *        edge and a marker dot riding the beam.
 * Right: two stacked channels, a sine and a soft square, each with the
 *        amplitude and frequency readout it is drawn with.
 */
#include "oled_canvas.h"

#define GRID_STEP 8
#define TRACE_MID 64
#define CH1_MID 30
#define CH2_MID 86
#define CH_LIMIT 18             /* channel gain cap, keeps a band in its lane */

/* Graticule: every 8 px, dotted so the trace stays readable on top. */
static void graticule(kso_canvas_t *c) {
    for (int x = GRID_STEP; x < (int)KSO_WIDTH; x += GRID_STEP) {
        for (int y = 0; y < (int)KSO_HEIGHT; y += 4) kso_px(c, x, y, true);
    }
    for (int y = GRID_STEP; y < (int)KSO_HEIGHT; y += GRID_STEP) {
        for (int x = 0; x < (int)KSO_WIDTH; x += 4) kso_px(c, x, y, true);
    }
}

/* Two harmonics: the slow one sets the shape, the fast one adds the ripple.
   One phase step per pixel column keeps the slope readable at 64 px wide. */
static int trace_y(const kso_state_t *s, int x, int amp) {
    int slow = (kso_sin32(s->now_ms / 34u + (uint32_t)x) * amp) / 127;
    int fast = (kso_sin32(s->now_ms / 13u + (uint32_t)x * 2u) * (amp / 3)) / 127;
    return TRACE_MID + slow + fast;
}

/* Trigger arrow on the left edge, filled, at the level the trace starts from. */
static void trigger(kso_canvas_t *c, int y) {
    kso_vline(c, 1, y - 3, 7, true);
    kso_vline(c, 2, y - 2, 5, true);
    kso_vline(c, 3, y - 1, 3, true);
    kso_px(c, 4, y, true);
}

/* Marker rides the same trace, so it always sits on the beam. */
static void marker(kso_canvas_t *c, const kso_state_t *s, int amp) {
    int x = 8 + (int)((s->now_ms / 45u) % 52u);
    kso_fill_circle(c, x, trace_y(s, x, amp), 1, true);
}

/* Fixed-width decimal digits, no printf: `count` digits plus a terminator. */
static void fmt_num(char *buf, unsigned value, int count) {
    for (int i = count; i > 0; i--) {
        buf[i - 1] = (char)('0' + value % 10u);
        value /= 10u;
    }
    buf[count] = '\0';
}

/* One right-half channel: 0 is a sine, 1 rails into a soft square.
   Consecutive samples are joined so a steep edge still reads as one trace. */
static void channel(kso_canvas_t *c, const kso_state_t *s, int mid, int amp,
                    unsigned freq, unsigned shape) {
    int prev = 0;
    for (int x = 2; x < 62; x++) {
        uint32_t phase = s->now_ms / (shape == 0u ? 30u : 52u) + (uint32_t)x * freq;
        int v = kso_sin32(phase);
        if (shape != 0u) {
            if (v > 40) v = 110;             /* square: hold the rail */
            else if (v < -40) v = -110;
            else v = v * 2;                  /* and slew between them */
        }
        int y = mid + v * amp / 127;
        if (x > 2) kso_line(c, x - 1, prev, x, y, true);
        else kso_px(c, x, y, true);
        prev = y;
    }
}

/* Channel caption: tag, amplitude in px and frequency index. */
static void channel_label(kso_canvas_t *c, const char *tag, int amp,
                          unsigned freq, int y) {
    char line[12];
    int n = 0;
    for (int i = 0; i < 3; i++) line[n++] = tag[i];
    line[n++] = ' ';
    line[n++] = 'A';
    line[n++] = (char)('0' + (amp / 10) % 10);
    line[n++] = (char)('0' + amp % 10);
    line[n++] = ' ';
    line[n++] = 'F';
    line[n++] = (char)('0' + (int)(freq % 10u));
    line[n] = '\0';
    kso_draw_text_centered(c, 32, y, line, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int amp = 2 + (int)s->wpm / 4;       /* wpm 0 still leaves 2 px of swing */
    if (amp > 24) amp = 24;

    graticule(c);
    int prev = trace_y(s, 0, amp);
    trigger(c, prev);
    for (int x = 1; x < (int)KSO_WIDTH; x++) {
        int y = trace_y(s, x, amp);
        kso_line(c, x - 1, prev, x, y, true);
        if (amp > 12) kso_line(c, x - 1, prev + 1, x, y + 1, true);   /* heavier beam */
        prev = y;
    }
    marker(c, s, amp);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char num[4];
    int amp1 = 6 + (int)s->wpm / 8;
    int amp2 = 5 + (int)s->wpm / 10;
    unsigned f1 = 1u + s->wpm / 45u;
    unsigned f2 = 1u + s->wpm / 30u;

    if (amp1 > CH_LIMIT) amp1 = CH_LIMIT;
    if (amp2 > CH_LIMIT) amp2 = CH_LIMIT;
    if (f1 > 3u) f1 = 3u;
    if (f2 > 3u) f2 = 3u;

    channel_label(c, "SIN", amp1, f1, 4);
    channel(c, s, CH1_MID, amp1, f1, 0u);
    for (int x = 2; x < 62; x += 3) kso_px(c, x, 52, true);   /* lane divider */
    channel_label(c, "SQR", amp2, f2, 56);
    channel(c, s, CH2_MID, amp2, f2, 1u);
    fmt_num(num, s->wpm, 3);
    kso_draw_text(c, 12, 112, "WPM", true);
    kso_draw_text(c, 38, 112, num, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
