// Animation: balanced
/*
 * PoC 302 — "Umbrella Rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the same shower seen from two distances. The canopy is a
 * parabola sampled in integer steps, its five ribs land on that same arc, and
 * every drop is a short slanted streak whose fall phase is now_ms divided by a
 * per-drop period. Nothing is remembered between frames, so one snapshot plus
 * one clock value always paint one frame.
 *
 * Left:  parabolic canopy with five ribs and a hooked handle, twelve drops,
 *        three splash crowns above the ground line.
 * Right: downpour over a sloped shingled roofline, eight-bar WPM meter under
 *        the eave beam.
 */
#include "oled_canvas.h"

#define DROPS_NEAR 12
#define DROPS_FAR_MAX 18
#define FALL_SPAN 140

/* Per-drop seeds from a plain index; no state, no tables. */
static uint32_t hash32(uint32_t v) {
    v ^= v >> 16;
    v *= 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return v;
}

/* Point on the canopy arc: apex at (cx, top), the dome falls hw/2 px at the
   rim. hw is positive at every call site, so the divisor cannot be zero. */
static int arc_y(int cx, int top, int hw, int x) {
    int dx = x > cx ? x - cx : cx - x;
    return top + (dx * dx) / (hw + hw);
}

/* Canopy: the arc, then five ribs from the apex that end on the arc. The middle
   rib is one pixel wide and the shaft continues from there. */
static void canopy(kso_canvas_t *c, int cx, int top, int hw) {
    for (int x = cx - hw; x <= cx + hw; x++) {
        kso_px(c, x, arc_y(cx, top, hw, x), true);
    }
    for (int rib = -2; rib <= 2; rib++) {
        int rx = cx + rib * (hw / 2);
        kso_line(c, cx, top, rx, arc_y(cx, top, hw, rx), true);
    }
}

/* One drop: a five pixel streak leaning left, tail above the head. */
static void drop(kso_canvas_t *c, int x, int y) {
    kso_line(c, x, y, x - 2, y + 4, true);
}

/* Splash crown: three ticks fanning off the ground line. The crown opens and
   closes on its own phase, so a landing reads without a particle store. */
static void crown(kso_canvas_t *c, int x, int ground, uint32_t phase) {
    int lift = 2 + (int)(phase % 3u);
    kso_px(c, x - 2, ground - 1, true);
    kso_px(c, x + 2, ground - 1, true);
    kso_px(c, x - 1, ground - lift, true);
    kso_px(c, x, ground - lift - 1, true);
    kso_px(c, x + 1, ground - lift, true);
}

/* Rain: one hashed column and period per drop, phase wrapped over the span the
   caller reserved, so drops recycle instead of piling up. */
static void rain(kso_canvas_t *c, uint32_t t, int count, uint32_t period, int span) {
    if (span < 1) span = 1;
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 15731u + 11u);
        int x = 4 + (int)(h % 57u);
        uint32_t per = period + (h >> 24) % 5u;
        int y = (int)((t / per + (h >> 8) % (uint32_t)FALL_SPAN) % (uint32_t)span) - 5;
        drop(c, x, y);
    }
}

/* Roof: the ridge loses one pixel per five columns, shingle ticks hang off it,
   and one horizontal eave beam closes the roof from below. */
static void roof(kso_canvas_t *c) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int ridge = 62 - (x * 12) / (int)KSO_WIDTH;
        kso_px(c, x, ridge, true);
        if ((x & 3) == 0) kso_vline(c, x, ridge + 1, 3, true);
        else if ((x & 3) == 2) kso_vline(c, x, ridge + 4, 2, true);
    }
    kso_hline(c, 0, 70, (int)KSO_WIDTH, true);
}

/* Eight-bar WPM meter: bar i is taller than bar i-1 and fills from the bottom,
   so the same eight columns read as a level and as a scale. Full scale is
   100 wpm, where the tallest bar reaches the eave beam above it. */
static void meter(kso_canvas_t *c, uint32_t wpm) {
    int level = (int)(wpm > 100u ? 100u : wpm);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 8;
        int hmax = 22 + i * 4;
        int lit = hmax * level / 100;
        kso_hline(c, x, 122, 4, true);
        if (lit > 0) kso_fill_rect(c, x, 122 - lit, 4, lit, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;

    /* twelve drops and one speed: typing only shortens the fall period */
    rain(c, s->now_ms, DROPS_NEAR, 30u - 12u * fast / 120u, FALL_SPAN + 4);

    canopy(c, 32, 58, 25);
    kso_vline(c, 32, 58, 48, true);             /* shaft through the canopy */
    kso_line(c, 32, 105, 32, 111, true);        /* hooked handle */
    kso_line(c, 32, 111, 37, 111, true);
    kso_line(c, 37, 111, 37, 106, true);

    kso_hline(c, 0, 121, (int)KSO_WIDTH, true);
    for (int i = 0; i < 3; i++) {
        crown(c, 12 + i * 22, 121, s->now_ms / (40u + (uint32_t)i * 9u) + (uint32_t)i * 7u);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    int count = 6 + (int)(fast / 8u);
    if (count > DROPS_FAR_MAX) count = DROPS_FAR_MAX;

    /* density and period both follow wpm; the span stops above the roof */
    rain(c, s->now_ms, count, 26u - 10u * fast / 120u, 56);
    roof(c);
    meter(c, (uint32_t)s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
