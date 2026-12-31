// Animation: always
/*
 * PoC 38 — "Holiday Lights" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. Every bulb and sparkle is a pure function of now_ms, so
 * the chase restarts in step with the clock instead of accumulating phase.
 * WPM only shortens the chase step time and quickens the strand drift.
 *
 * Left:  two sagging bulb strings; the upper one cycles CHASE -> PAIRS ->
 *        BLINK patterns, bulbs drawn filled with glow rays when lit and as
 *        outlines when dark, pattern name along the bottom.
 * Right: three dotted sparkle strands with twinkling 4-point stars drifting
 *        down the strands, plus the WPM readout.
 */
#include "oled_canvas.h"

#define BULBS 8
#define BULBS2 5
#define STRANDS 3
#define SPARKS 4

static const char *const PATTERN_NAME[3] = {"CHASE", "PAIRS", "BLINK"};

static uint8_t hash8(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    n ^= n >> 16;
    return (uint8_t)(n & 0xFFu);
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

/* Thin ring outline, r=1 is a plus shape. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, on);
        }
    }
}

/* 4-point sparkle star with arms of length arm. */
static void sparkle(kso_canvas_t *c, int x, int y, int arm) {
    kso_px(c, x, y, true);
    for (int k = 1; k <= arm; k++) {
        kso_px(c, x + k, y, true);
        kso_px(c, x - k, y, true);
        kso_px(c, x, y + k, true);
        kso_px(c, x, y - k, true);
    }
}

/* One bulb hanging from wire point (bx,wy): lit = filled + rays, dark = ring. */
static void bulb(kso_canvas_t *c, int bx, int wy, bool lit) {
    int by = wy + 5;
    kso_vline(c, bx, wy + 1, 4, true);              /* socket drop */
    if (lit) {
        kso_fill_circle(c, bx, by, 2, true);
        kso_px(c, bx, by - 4, true);
        kso_px(c, bx, by + 4, true);
        kso_px(c, bx - 4, by, true);
        kso_px(c, bx + 4, by, true);
    } else {
        ring(c, bx, by, 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int step_ms = 150 - (int)s->wpm / 2;           /* wpm speeds the chase */
    if (step_ms < 70) step_ms = 70;
    uint32_t tick = s->now_ms / (uint32_t)step_ms;
    int pattern = (int)((s->now_ms / 2600u) % 3u);

    kso_draw_text_centered(c, 32, 2, "LIGHTS", true);

    /* upper string: sagging wire + chase bulbs */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int d = x - 32;
        kso_px(c, x, 14 + (d * d) / 56, true);
    }
    for (int i = 0; i < BULBS; i++) {
        int bx = 4 + i * 8;
        int d = bx - 32;
        int wy = 14 + (d * d) / 56;
        bool lit;
        if (pattern == 0) lit = ((int)(tick % 8u) == i);            /* chase */
        else if (pattern == 1) lit = ((i & 1) == (int)(tick & 1u));  /* pairs */
        else lit = ((tick & 1u) == 0u);                             /* blink all */
        bulb(c, bx, wy, lit);
    }

    /* lower string, smaller sag, opposite phase */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int d = x - 32;
        kso_px(c, x, 62 + (d * d) / 90, true);
    }
    for (int i = 0; i < BULBS2; i++) {
        int bx = 6 + i * 13;
        int d = bx - 32;
        int wy = 62 + (d * d) / 90;
        bool lit;
        if (pattern == 0) lit = ((int)((tick + 3u) % 8u) == i * 2);
        else if (pattern == 1) lit = ((i & 1) != (int)(tick & 1u));
        else lit = ((tick & 1u) != 0u);
        bulb(c, bx, wy, lit);
    }

    kso_hline(c, 0, 104, 64, true);
    kso_draw_text_centered(c, 32, 118, PATTERN_NAME[pattern], true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int drift_ms = 600 - (int)s->wpm / 3;          /* wpm quickens the drift */
    if (drift_ms < 300) drift_ms = 300;
    uint32_t drift = s->now_ms / (uint32_t)drift_ms;

    kso_draw_text(c, 2, 2, "WPM", true);
    draw_u32(c, 26, 2, s->wpm);

    for (int t = 0; t < STRANDS; t++) {
        int sx = 12 + t * 20;
        for (int y = 10; y <= 112; y += 3) kso_px(c, sx, y, true);   /* dotted strand */
        for (int k = 0; k < SPARKS; k++) {
            uint32_t n = (uint32_t)(t * 7919 + k * 104729) + 555u;
            int sy = 12 + (int)((n + drift) % 100u);
            int sxp = sx + (kso_sin32(s->now_ms / 350u + (uint32_t)(k * 13 + t * 7)) * 2) / 127;
            if ((hash8(s->now_ms / 230u + (uint32_t)(t * 17 + k * 31)) & 3u) == 0u) continue;
            sparkle(c, sxp, sy, (k & 1) == 0 ? 2 : 1);
        }
    }

    kso_hline(c, 0, 120, 64, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
