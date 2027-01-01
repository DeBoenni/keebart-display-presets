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
 *        three splash crowns above the ground line. The canopy performs an
 *        eased bounce on a 3000 ms cycle; the handle follows 100 ms later.
 * Right: downpour over a sloped shingled roofline, eight-bar WPM meter under
 *        the eave beam that pulses in a staggered wave on each keypress.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_in for drop gravity, ease_out for the canopy lift and the
 *   meter's press pulse, ease_in_out for the canopy settle. All durations
 *   are multiples of 100 ms; motion is computed per frame from now_ms.
 *   Layers: HERO = the canopy bounce (anticipation dip 100 ms -> ease_out
 *   lift 400 ms -> hold -> ease_in_out settle 500 ms; the handle trails
 *   100 ms behind as follow-through). SUPPORT = rain drops (100 ms
 *   stagger, capped 500 ms; eased gravity fall with 1 px sine arc sway and
 *   Bayer fades at the span edges) and the meter wave (100 ms stagger per
 *   bar, capped 500 ms). TEXTURE = splash crowns on 300 ms open-close
 *   cycles staggered 100 ms apart, Bayer-faded as they close. The roof,
 *   ground line and eave beam hold still as anchors. One wow moment per
 *   3000 ms bounce.
 */
#include "oled_canvas.h"

#define DROPS_NEAR 12
#define DROPS_FAR_MAX 18
#define FALL_SPAN 140

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (gravity) */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {              /* symmetric swell / settle */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256 - 8;          /* -8..8: rising half sine */
    return ((kso_sin32((uint32_t)(phase & 31)) + 127) * 128) / 127;
}

/* 4x4 Bayer threshold for 1-bit fades: a pixel is on when its threshold is
   below `level` (0..16), so level simulates opacity. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, true);
}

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

/* HERO: canopy lift (px, negative = up) on a 3000 ms cycle — frame 5
   anticipates (dips 1 px), frames 6..9 lift 2 px with ease_out over 400 ms,
   frames 10..19 hold, frames 20..24 settle back with ease_in_out over
   500 ms (follow-through). */
static int canopy_lift(int f) {
    if (f == 5) return 1;                            /* anticipation dip */
    if (f >= 6 && f <= 9) {                          /* lift, ease_out */
        int p = (f - 6) * 256 / 4;
        return 1 - (ease_out(p) * 3 + 128) / 256;
    }
    if (f >= 10 && f <= 19) return -2;               /* hold */
    if (f >= 20 && f <= 24) {                        /* settle, ease_in_out */
        int p = (f - 20) * 256 / 5;
        return -2 + (ease_in_out(p) * 2 + 128) / 256;
    }
    return 0;
}

/* One drop: a five pixel streak leaning left, tail above the head, plotted
   through the Bayer dither at `level`. */
static void drop_d(kso_canvas_t *c, int x, int y, int level) {
    for (int k = 0; k < 5; k++)
        dpx(c, x - k / 2, y + k, level);
}

/* Splash crown: three ticks fanning off the ground line on a 300 ms
   open-close cycle, Bayer-faded as it closes (follow-through after the
   drop lands). */
static void crown(kso_canvas_t *c, int x, int ground, uint32_t now_ms, int i) {
    uint32_t ph = (now_ms / 100u + (uint32_t)i) % 3u;   /* 100 ms stagger */
    int lift = 2 + (int)ph;
    int level = 16 - (int)ph * 5;
    dpx(c, x - 2, ground - 1, level);
    dpx(c, x + 2, ground - 1, level);
    dpx(c, x - 1, ground - lift, level);
    dpx(c, x, ground - lift - 1, level);
    dpx(c, x + 1, ground - lift, level);
}

/* Rain: one hashed column and eased cycle per drop. Each drop falls `span`
   px from y = -5 with ease_in (gravity) over a quantized 300..1200 ms
   period (typing shortens it), staggered 100 ms per drop (capped 500 ms),
   with a 1 px sine arc sway and Bayer fades at both span edges. */
static void rain(kso_canvas_t *c, uint32_t t, int count, int span,
                 uint32_t fast) {
    if (span < 1) span = 1;
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 15731u + 11u);
        int x = 4 + (int)(h % 57u);
        int per_ms = 600 + (int)((h >> 24) % 7u) * 100 - (int)(fast / 20u) * 100;
        if (per_ms < 300) per_ms = 300;
        uint32_t per = (uint32_t)per_ms;
        uint32_t tt = t - (uint32_t)(i % 5) * 100u + (h >> 8) % per;
        int p = (int)((tt % per) * 256u / per);
        int y = -5 + ease_in(p) * span / 256;
        x += kso_sin32((uint32_t)(p / 16)) / 127;               /* arc */
        int rel = y + 5;                                        /* 0..span */
        int level = 16;
        if (rel < 8) level = 2 + rel * 2;                       /* fade in */
        if (rel > span - 8) level = (span - rel) * 2 + 2;       /* fade out */
        drop_d(c, x, y, level);
    }
}

/* Roof: the ridge loses one pixel per five columns, shingle ticks hang off it,
   and one horizontal eave beam closes the roof from below. Static anchor. */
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
   100 wpm, where the tallest bar reaches the eave beam above it. Each
   keypress adds a +2 px pulse that decays with ease_out over 200 ms,
   staggered 100 ms per bar (capped 500 ms) — a wave across the meter. */
static void meter(kso_canvas_t *c, const kso_state_t *s) {
    int level = (int)(s->wpm > 100u ? 100u : s->wpm);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 8;
        int hmax = 22 + i * 4;
        int lit = hmax * level / 100;
        if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
            uint32_t el = s->now_ms - s->last_press_ms -
                          (uint32_t)(i % 5) * 100u;
            if (el < 200u)
                lit += (256 - ease_out((int)(el * 256u / 200u))) * 2 / 256;
        }
        if (lit > hmax + 2) lit = hmax + 2;
        kso_hline(c, x, 122, 4, true);
        if (lit > 0) kso_fill_rect(c, x, 122 - lit, 4, lit, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    uint32_t now = s->now_ms;
    int f = (int)((now % 3000u) / 100u);
    int lift = canopy_lift(f);
    /* follow-through: the handle trails the canopy by 1 frame (100 ms) */
    int hlift = canopy_lift(f > 0 ? f - 1 : 29);

    rain(c, now, DROPS_NEAR, FALL_SPAN + 4, fast);

    canopy(c, 32, 58 + lift, 25);
    kso_vline(c, 32, 58 + lift, 48 + hlift - lift, true); /* shaft */
    kso_line(c, 32, 105 + hlift, 32, 111 + hlift, true);   /* hooked handle */
    kso_line(c, 32, 111 + hlift, 37, 111 + hlift, true);
    kso_line(c, 37, 111 + hlift, 37, 106 + hlift, true);

    kso_hline(c, 0, 121, (int)KSO_WIDTH, true);
    for (int i = 0; i < 3; i++) {
        crown(c, 12 + i * 22, 121, now, i);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t fast = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    int count = 6 + (int)(fast / 8u);
    if (count > DROPS_FAR_MAX) count = DROPS_FAR_MAX;

    /* density and period both follow wpm; the span stops above the roof */
    rain(c, s->now_ms, count, 56, fast);
    roof(c);
    meter(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
