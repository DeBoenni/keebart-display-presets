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
 */
#include "oled_canvas.h"

/* Integer square root for v >= 0 (bell arcs only need v <= ~400). */
static int isqrt(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return r;
}

/* Pulse step period in ms; faster when typing. */
static uint32_t pulse_step(const kso_state_t *s) {
    int step = 600 - (int)s->wpm * 4;
    if (step < 200) step = 200;
    return (uint32_t)step;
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

/* One jellyfish. phase drives pulse; expand>0 means contracted (jets up). */
static void jelly(kso_canvas_t *c, const kso_state_t *s, int cx, int base_cy,
                  int R, uint32_t phase_off) {
    uint32_t phase = s->now_ms / pulse_step(s) + phase_off;
    int expand = kso_sin32(phase);                      /* +127 expanded? -> contract */
    int r = R - (expand * 2) / 127;                     /* R-2 .. R+2 */
    int cy = base_cy - (expand * 4) / 127;              /* up while contracting */
    jelly_bell(c, cx, cy, r, phase);
    jelly_tentacles(c, cx, cy, r, phase + 6u);         /* tentacles lag the bell */
}

/* Bubble ring (r=1 plus shape, r=2 8-pixel ring). */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Rising wobbling bubbles between y0..y1. */
static void bubbles(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                    int count, uint32_t seed_base) {
    int span = y1 - y0;
    if (span <= 0) return;
    uint32_t tick = (s->now_ms / 50u) % 100000u;
    int speed = 1 + (int)s->wpm / 30;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed_base;
        int x0 = (int)((n >> 24) % 60u) + 2;
        int rise = 1 + (int)((n >> 20) & 3u);
        int y = y1 - (int)((tick * (uint32_t)(speed + rise) + (n & 0xFFFFu) * 7u) %
                           (uint32_t)span);
        int wob = (kso_sin32(s->now_ms / 260u + (uint32_t)i * 9u) * 2) / 127;
        ring(c, x0 + wob, y, ((n >> 16) & 1u) ? 2 : 1);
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
