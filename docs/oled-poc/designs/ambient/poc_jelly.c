// Animation: balanced
/*
 * PoC 7 — "Jellyfish" (OLED 64x128, Sofle Choc Pro).
 *
 * Deep-sea jellyfish with a pulsing bell and lagging tentacles, deterministic
 * from now_ms. Balanced mode: ~10 fps while active, throttles when idle. The
 * pulse rate reacts to typing: the jelly gets "excited" and pulses faster
 * with higher wpm (period shrinks from 600 ms toward 200 ms per step).
 *
 * Left:  one big jellyfish (bell radius oscillates R-2..R+2 via kso_sin32,
 *        bell contracts -> jelly jets upward), 5 wavy tentacles + 2 thick
 *        oral arms trailing with a phase lag, rising bubbles, "JELLY" title
 *        and the layer name at the bottom.
 * Right: a loose school of three smaller jellies at staggered phases and
 *        drifting x, bubbles, a seabed with pebbles and a starfish, and a
 *        WPM readout.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the pulse is sinusoidal (naturally eased); each jet now has a
 *     1-frame anticipation — in the phase window just before contraction the
 *     bell puffs 1px wider and sinks 1px (counter-move before the up-jet).
 *   Layers: HERO = the big jelly's pulse-jet (left) / the school (right);
 *     SUPPORT = bubbles, which Bayer-fade within 8px of the surface so they
 *     dissolve instead of popping; TEXTURE = the seabed and drifting school.
 *   Follow-through: tentacles and oral arms trail the bell on a phase lag
 *     (phase + 6), settling after each jet.
 *   Timing: pulse step rounded to 100ms (200..600ms), bubble tick quantized
 *     50->100ms, wobble 260->300ms; all constants multiples of 100ms.
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* Integer square root for v >= 0 (bell arcs only need v <= ~400). */
static int isqrt(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return r;
}

/* Pulse step period in ms; faster when typing. Rounded to 100ms so the beat
 * stays on the frame quantum. */
static uint32_t pulse_step(const kso_state_t *s) {
    int step = 600 - (int)s->wpm * 4;
    if (step < 200) step = 200;
    return (uint32_t)((step / 100) * 100);
}

/* Bell: top arc, scalloped 2px rim, inner arc hint. r = bell radius. */
static void jelly_bell(kso_canvas_t *c, int cx, int cy, int r, uint32_t phase) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = isqrt(r * r - dx * dx);
        kso_px(c, cx + dx, cy - dy, true);
    }
    for (int dx = -r; dx <= r; dx++) {
        int bump = kso_sin32(phase * 2u + (uint32_t)(dx + r) * 3u) > 0 ? 1 : 0;
        kso_px(c, cx + dx, cy + bump, true);
        kso_px(c, cx + dx, cy + 1 + bump, true);
    }
    int r2 = r - 3;
    if (r2 > 1) {
        for (int dx = -r2; dx <= r2; dx++) {
            int dy = isqrt(r2 * r2 - dx * dx);
            if (dy >= r2 / 2) kso_px(c, cx + dx, cy - dy, true);
        }
    }
}

/* 5 outer tentacles + 2 central oral arms, phase-lagged wavy strands. */
static void jelly_tentacles(kso_canvas_t *c, int cx, int cy, int r, uint32_t phase) {
    for (int i = 0; i < 5; i++) {
        int off = (i - 2) * r / 3;
        int len = r + 6 + (i & 1) * 4;
        for (int t = 0; t <= len; t++) {
            int amp = 1 + t / 5;
            int x = cx + off +
                (kso_sin32(phase * 3u + (uint32_t)i * 11u + (uint32_t)t * 2u) * amp) / 127;
            kso_px(c, x, cy + 2 + t, true);
        }
    }
    for (int t = 0; t <= r + 10; t++) {
        int x = cx + (kso_sin32(phase * 3u + 40u + (uint32_t)t * 2u) * (1 + t / 5)) / 127;
        kso_px(c, x, cy + 2 + t, true);
        kso_px(c, x + 1, cy + 2 + t, true);
    }
}

/* One jellyfish. phase drives pulse; expand>0 means contracted (jets up).
 * Anticipation: in the phase window just before each contraction the bell
 * puffs 1px wider and sinks 1px — a counter-move before the up-jet. */
static void jelly(kso_canvas_t *c, const kso_state_t *s, int cx, int base_cy,
                  int R, uint32_t phase_off) {
    uint32_t phase = s->now_ms / pulse_step(s) + phase_off;
    int expand = kso_sin32(phase);
    int antic = (phase & 31u) >= 28u ? 1 : 0;           /* pre-jet inhale */
    int r = R - (expand * 2) / 127 + antic;             /* R-2 .. R+3 */
    int cy = base_cy - (expand * 4) / 127 + antic;     /* up while contracting */
    jelly_bell(c, cx, cy, r, phase);
    jelly_tentacles(c, cx, cy, r, phase + 6u);         /* tentacles lag the bell */
}

/* Bubble ring (r=1 plus shape, r=2 8-pixel ring), plotted through the Bayer
 * matrix so bubbles can fade near the surface. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r && bayer_on(cx + dx, cy + dy, level))
                kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Rising wobbling bubbles between y0..y1. Linear rise is kept on purpose
 * (buoyant continuous loop, spec-exempt); each bubble Bayer-fades within 8px
 * of the surface so it dissolves instead of popping (follow-through). */
static void bubbles(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                    int count, uint32_t seed_base) {
    int span = y1 - y0;
    if (span <= 0) return;
    uint32_t tick = (s->now_ms / 100u) % 100000u;      /* quantized */
    int speed = 1 + (int)s->wpm / 30;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed_base;
        int x0 = (int)((n >> 24) % 60u) + 2;
        int rise = 1 + (int)((n >> 20) & 3u);
        int y = y1 - (int)((tick * (uint32_t)(speed + rise) + (n & 0xFFFFu) * 7u) %
                           (uint32_t)span);
        int wob = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 9u) * 2) / 127;
        int level = 16;
        if (y < y0 + 8) level = (y - y0) * 2;          /* surface fade */
        ring(c, x0 + wob, y, ((n >> 16) & 1u) ? 2 : 1, level);
    }
}

static void draw_wpm(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

/* Layer name truncated to 10 chars, centered. */
static void draw_layer(kso_canvas_t *c, const kso_state_t *s, int y) {
    char buf[11];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 10; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "JELLY", true);
    jelly(c, s, 32, 50, 13, 0u);
    bubbles(c, s, 20, 108, 8, 555u);
    kso_hline(c, 0, 116, 64, true);
    draw_layer(c, s, 120);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "DEEP SEA", true);

    /* three jellies at staggered phases, drifting sideways */
    static const uint8_t JX[3] = {16, 46, 24};
    static const uint8_t JY[3] = {36, 62, 92};
    static const uint8_t JR[3] = {6, 8, 5};
    for (int i = 0; i < 3; i++) {
        int cx = JX[i] + (kso_sin32(s->now_ms / 700u + (uint32_t)i * 9u) * 4) / 127;
        jelly(c, s, cx, JY[i], JR[i], (uint32_t)i * 11u + 5u);
    }

    bubbles(c, s, 20, 108, 7, 909u);

    /* seabed with pebbles and a starfish */
    kso_hline(c, 0, 112, 64, true);
    kso_px(c, 8, 110, true);
    kso_px(c, 9, 110, true);
    kso_px(c, 52, 111, true);
    kso_px(c, 44, 108, true);
    kso_px(c, 43, 108, true);
    kso_px(c, 45, 108, true);
    kso_px(c, 44, 107, true);
    kso_px(c, 44, 109, true);

    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_wpm(c, 24, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
