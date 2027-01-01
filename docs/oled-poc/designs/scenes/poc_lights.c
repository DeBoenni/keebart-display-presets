// Animation: always
/*
 * PoC 38 — "Holiday Lights" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. Every bulb and sparkle is a pure function of now_ms, so
 * the chase restarts in step with the clock instead of accumulating phase.
 * WPM only shortens the chase cycle and quickens the strand drift.
 *
 * Left:  two sagging bulb strings; the upper one cycles CHASE -> PAIRS ->
 *        BLINK patterns, bulbs drawn with a dithered fill whose density
 *        ignites and decays, glow rays at full brightness, pattern name
 *        along the bottom.
 * Right: three dotted sparkle strands with twinkling 4-point stars drifting
 *        down the strands, plus the WPM readout.
 *
 * Motion: easing family is decelerate-first (ease_out) for bulb ignition,
 * accelerate (ease_in) for bulb decay, symmetric (ease_in_out) for the
 * sparkle arm pulse.
 * HERO left  = the bulb strings: each bulb runs an 800 ms brightness cycle
 *              (500 ms at high WPM) — ignite ease-out over 200 ms through a
 *              4x4 Bayer density ramp, decay ease-in over 300 ms, then dark.
 *              CHASE staggers bulbs one frame (100 ms) apart so the light
 *              travels; PAIRS offsets the even/odd groups by 200 ms; BLINK
 *              fires all together (pattern semantics, no stagger).
 * HERO right = the sparkle stars: arm length pulses 1..2..1 px through
 *              ease_in_out on a 600 ms cycle, staggered 100 ms per spark,
 *              while the stars drift down the strands (continuous loop,
 *              linear by design, quantized to 100 ms frames).
 * SUPPORT    = sagging wires, socket drops, pattern name, WPM readout.
 * TEXTURE    = the strand sway (300 ms sine) and the 200 ms twinkle gate.
 * All beats are multiples of 100 ms; the traveling chase is the one wow
 * moment.
 */
#include "oled_canvas.h"

#define BULBS 8
#define BULBS2 5
#define STRANDS 3
#define SPARKS 4

static const char *const PATTERN_NAME[3] = {"CHASE", "PAIRS", "BLINK"};

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: ignitions */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: decays */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: pulses */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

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

/* Bulb brightness on a quantized cycle: ignite ease-out over 200 ms,
   decay ease-in over 300 ms, then dark until the cycle wraps. `local` is
   the bulb's own clock, already staggered and wrapped by the caller. */
static int bulb_density(uint32_t local) {
    if (local < 200u) return (ease_out((int)(local * 256u / 200u)) * 16) / 256;
    if (local < 500u)
        return ((256 - ease_in((int)((local - 200u) * 256u / 300u))) * 16) / 256;
    return 0;
}

/* One bulb hanging from wire point (bx,wy): glass rim always drawn, the
   interior fills through a Bayer gate at `density` (0..16), glow rays
   appear at density >= 12. */
static void bulb(kso_canvas_t *c, int bx, int wy, int density) {
    int by = wy + 5;
    kso_vline(c, bx, wy + 1, 4, true);              /* socket drop */
    ring(c, bx, by, 2, true);                       /* glass rim */
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx * dx + dy * dy < 2 && dither_px(bx + dx, by + dy, density))
                kso_px(c, bx + dx, by + dy, true);
        }
    }
    if (density >= 12) {                            /* glow rays */
        kso_px(c, bx, by - 4, true);
        kso_px(c, bx, by + 4, true);
        kso_px(c, bx - 4, by, true);
        kso_px(c, bx + 4, by, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Chase clock quantized to 100 ms frames: 800 ms cycle at rest,
       500 ms at high WPM. Per-bulb stagger is one frame (100 ms). */
    uint32_t cycle = 800u - (uint32_t)(s->wpm / 34u) * 100u;
    if (cycle < 500u) cycle = 500u;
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
        uint32_t local;
        if (pattern == 0)      local = (s->now_ms - (uint32_t)i * 100u) % cycle;
        else if (pattern == 1) local = (s->now_ms - (uint32_t)(i & 1) * 200u) % cycle;
        else                   local = s->now_ms % cycle;
        bulb(c, bx, wy, bulb_density(local));
    }

    /* lower string, smaller sag, opposite phase (400 ms offset) */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int d = x - 32;
        kso_px(c, x, 62 + (d * d) / 90, true);
    }
    for (int i = 0; i < BULBS2; i++) {
        int bx = 6 + i * 13;
        int d = bx - 32;
        int wy = 62 + (d * d) / 90;
        uint32_t local;
        if (pattern == 0)      local = (s->now_ms + 400u - (uint32_t)i * 100u) % cycle;
        else if (pattern == 1) local = (s->now_ms + 400u - (uint32_t)(i & 1) * 200u) % cycle;
        else                   local = (s->now_ms + 400u) % cycle;
        bulb(c, bx, wy, bulb_density(local));
    }

    kso_hline(c, 0, 104, 64, true);
    kso_draw_text_centered(c, 32, 118, PATTERN_NAME[pattern], true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Drift clock quantized to 100 ms frames: 600 ms per step at rest,
       300 ms at high WPM. Continuous loop, linear by design. */
    uint32_t drift_ms = 600u - (uint32_t)(s->wpm / 40u) * 100u;
    if (drift_ms < 300u) drift_ms = 300u;
    uint32_t drift = s->now_ms / drift_ms;

    kso_draw_text(c, 2, 2, "WPM", true);
    draw_u32(c, 26, 2, s->wpm);

    for (int t = 0; t < STRANDS; t++) {
        int sx = 12 + t * 20;
        for (int y = 10; y <= 112; y += 3) kso_px(c, sx, y, true);   /* dotted strand */
        for (int k = 0; k < SPARKS; k++) {
            uint32_t n = (uint32_t)(t * 7919 + k * 104729) + 555u;
            int sy = 12 + (int)((n + drift) % 100u);
            int sxp = sx + (kso_sin32(s->now_ms / 300u + (uint32_t)(k * 13 + t * 7)) * 2) / 127;
            if ((hash8(s->now_ms / 200u + (uint32_t)(t * 17 + k * 31)) & 3u) == 0u) continue;
            /* Arm pulse (HERO right): 1..2..1 px through ease_in_out on a
               600 ms cycle, staggered 100 ms per spark. */
            uint32_t local = (s->now_ms - (uint32_t)k * 100u) % 600u;
            int tri = (int)(local < 300u ? local * 256u / 300u
                                         : (600u - local) * 256u / 300u);
            int arm = 1 + ease_in_out(tri) / 256;         /* 1..2 */
            sparkle(c, sxp, sy, arm);
        }
    }

    kso_hline(c, 0, 120, 64, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
