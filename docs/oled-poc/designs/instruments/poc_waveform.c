// Animation: balanced
/*
 * PoC 91 — "Typing Waveform" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: redraws on the animation cadence while awake. A scrolling
 * oscilloscope trace whose impulses are derived by hashing 20 ms time
 * buckets (never rand()); the last keypress injects one big spike that
 * rings down as it scrolls left. Inspired by TurtleAnimations
 * legacy/oscillator.py and legacy/oscillator2.py (time-stepped pulsing waves).
 *
 * Left:  dotted graticule plus the scrolling bipolar trace, with a marker
 *        at the column of last_press_ms.
 * Right: PEAK and RMS digits of the same trace, a peak bar, and a mini strip
 *        of the 16 most recent impulse heights.
 *
 * Motion: easing family = ease-out for the impulse ring-down (fast initial
 *         decay, gentle tail) replacing the linear ramp; the scroll itself
 *         is a continuous loop and stays linear per spec. HERO = press spike
 *         + its ring-down; SUPPORT = mini-strip impulses (Bayer-dithered
 *         200 ms fade-in per bucket) and the spike marker halo (300 ms
 *         dithered fade); TEXTURE = graticule. All durations are multiples
 *         of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out shapes the impulse ring-down; marker halo and mini-strip impulses
 * fade via 4x4 Bayer ordered dithering. All durations are multiples of
 * 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define STEP_MS 20u
#define COLS 60
#define MID_Y 64

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* Ring-down in 0..256 over 48 columns, eased: fast initial decay with a
 * gentle tail (ease-out shape) instead of a linear ramp. */
static int decay256(int age) {
    if (age < 0 || age >= 48) return 0;
    return 256 - ease_out((age * 256) / 48);
}

static uint32_t isqrt32(uint32_t n) {
    uint32_t res = 0u, bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) { n -= res + bit; res = (res >> 1u) + bit; }
        else { res >>= 1u; }
        bit >>= 2;
    }
    return res;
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

static uint32_t impulse_rate(const kso_state_t *s) {
    return 6u + (uint32_t)s->wpm / 4u;   /* impulse probability in % */
}

/* Trace samples (px offset from MID_Y) for this frame, plus peak and rms. */
static void compute_wave(const kso_state_t *s, int *v, int *peak, int *rms) {
    int32_t base = (int32_t)(s->now_ms / STEP_MS) - (COLS - 1);
    uint32_t rate = impulse_rate(s);
    int32_t press_col = -1;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        press_col = (int32_t)(s->last_press_ms / STEP_MS) - base;
    }
    int maxa = 0;
    uint32_t acc = 0u;
    for (int x = 0; x < COLS; x++) {
        int32_t sum = 0;
        for (int i = 0; i <= x; i++) {
            uint32_t h = hash32((uint32_t)(base + i) * 2654435761u ^ 0x9e3779b9u);
            if ((h % 100u) < rate) {
                int sign = ((h >> 16) & 1u) ? 1 : -1;
                int amp = 8 + (int)((h >> 8) % 28u);
                sum += sign * (int32_t)amp * decay256(x - i) / 256;
            }
        }
        if (press_col >= 0 && x >= press_col) {
            sum += 150 * decay256(x - press_col) / 256;
        }
        if (sum > 600) sum = 600;
        if (sum < -600) sum = -600;
        v[x] = (int)(sum / 8);
        int a = sum < 0 ? -(int)sum : (int)sum;
        if (a > maxa) maxa = a;
        acc += (uint32_t)(v[x] * v[x]);
    }
    *peak = maxa / 8;
    *rms = (int)isqrt32(acc / (uint32_t)COLS);
}

static int clamp_y(int y) {
    if (y < 10) return 10;
    if (y > 118) return 118;
    return y;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s, const int *v) {
    /* dotted graticule */
    for (int x = 2; x < 62; x += 8)
        for (int y = 10; y < 120; y += 4) kso_px(c, x, y, true);
    for (int y = 16; y < 120; y += 16)
        for (int x = 2; x < 62; x += 4) kso_px(c, x, y, true);
    kso_hline(c, 2, MID_Y, 60, true);

    /* spike marker at the last-press column */
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        int32_t base = (int32_t)(s->now_ms / STEP_MS) - (COLS - 1);
        int32_t pc = (int32_t)(s->last_press_ms / STEP_MS) - base;
        if (pc >= 0 && pc < COLS) {
            int mx = 2 + (int)pc;
            kso_px(c, mx, 6, true);
            kso_px(c, mx - 1, 7, true);
            kso_px(c, mx + 1, 7, true);
            kso_px(c, mx, 8, true);
            /* follow-through: a Bayer-dithered halo fades over 300 ms
             * after the press */
            uint32_t age = s->now_ms - s->last_press_ms;
            if (age < 300u) {
                int op = (int)((300u - age) * 16u / 300u);
                for (int j = -2; j <= 2; j++) {
                    for (int i = -2; i <= 2; i++) {
                        if (dither_on(mx + i, 7 + j, op)) kso_px(c, mx + i, 7 + j, true);
                    }
                }
            }
        }
    }

    int prev = clamp_y(MID_Y - v[0]);
    for (int x = 1; x < COLS; x++) {
        int y = clamp_y(MID_Y - v[x]);
        kso_line(c, 1 + x, prev, 2 + x, y, true);
        prev = y;
    }
    kso_draw_text(c, 2, 121, "20MS/DIV", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s, const int *v, int peak, int rms) {
    kso_draw_text_centered(c, 32, 2, "WAVEFORM", true);

    kso_draw_text(c, 2, 20, "PEAK", true);
    draw_u32(c, 34, 20, (uint32_t)peak);
    kso_draw_text(c, 2, 32, "RMS", true);
    draw_u32(c, 34, 32, (uint32_t)rms);
    kso_draw_text(c, 2, 44, "PX", true);

    int plen = peak * 56 / 75;
    if (plen > 58) plen = 58;
    kso_rect(c, 2, 54, 60, 10, true);
    if (plen > 0) kso_fill_rect(c, 3, 55, plen, 8, true);

    /* mini strip: impulse heights of the 16 most recent buckets */
    int32_t base = (int32_t)(s->now_ms / STEP_MS) - (COLS - 1);
    uint32_t rate = impulse_rate(s);
    kso_draw_text(c, 2, 74, "STRIP", true);
    kso_hline(c, 2, 100, 60, true);
    for (int k = 0; k < 16; k++) {
        int32_t b = base + (COLS - 16) + k;
        uint32_t h = hash32((uint32_t)b * 2654435761u ^ 0x9e3779b9u);
        if ((h % 100u) < rate) {
            int hgt = 2 + (int)((h >> 8) % 9u);
            /* each impulse fades in through Bayer dither over 200 ms of
             * bucket age, so new bars grow in instead of popping */
            uint32_t bage = (uint32_t)(s->now_ms / STEP_MS - b) * STEP_MS;
            int op = bage < 200u ? (int)(bage * 16u / 200u) : 16;
            for (int j = 0; j < hgt; j++) {
                for (int i = 0; i < 2; i++) {
                    if (dither_on(3 + k * 3 + i, 100 - hgt + j, op)) {
                        kso_px(c, 3 + k * 3 + i, 100 - hgt + j, true);
                    }
                }
            }
        }
    }

    /* instantaneous value bar */
    int cur = v[COLS - 1];
    if (cur < 0) cur = -cur;
    int cw = cur * 32 / 75;
    if (cw > 32) cw = 32;
    kso_draw_text(c, 2, 110, "NOW", true);
    kso_rect(c, 26, 106, 36, 12, true);
    if (cw > 0) kso_fill_rect(c, 28, 108, cw, 8, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    int v[COLS];
    int peak, rms;
    compute_wave(s, v, &peak, &rms);
    kso_clear(c);
    if (s->is_left) render_left(c, s, v);
    else render_right(c, s, v, peak, rms);
}
