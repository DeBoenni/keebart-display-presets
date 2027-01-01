// Animation: always
/*
 * PoC 7 — "Aquarium" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Two tanks, both driven entirely by now_ms:
 * fish sweep a ping-pong track, weeds sway from a planted base, bubbles climb
 * fixed columns and restart at the sand. Nothing is remembered between frames.
 *
 * Left:  two small fish, three swaying weeds, six bubbles, sand and pebbles.
 * Right: one large fish crossing, eight bubbles, surface wave, WPM readout.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: ease_out on every track sweep (decelerate into the tank edge),
 *     ease_in_out on the big-fish crossing; linear kept only for the
 *     continuous bubble climb (buoyant loop), which the spec exempts.
 *   Layers: HERO = the fish (boldest move: 100ms anticipation counter-move
 *     before each sweep, 200ms hold on landing, sine arc mid-sweep);
 *     SUPPORT = bubbles (100ms stagger per column, capped at 500ms, sine
 *     wobble); TEXTURE = weeds, Bayer-dithered sand shimmer, surface wave.
 *   Follow-through: tails wag on a 100ms-delayed sine behind the body; the
 *     big fish dissolves at the tank edges via 4x4 Bayer dithering instead
 *     of popping in/out.
 *   Timing: all cycles quantized to 100ms (2000ms per sweep direction,
 *     4000ms big-fish round trip, 100ms tail lag).
 */
#include "oled_canvas.h"

#define AQ_BUBBLES 6
#define AQ_BUBBLES_BIG 8
#define AQ_TRACK 80
#define AQ_SAND 104
#define AQ_HALF_MS 2000u   /* one sweep direction: 200 hold + 100 anti + 1600 move + 100 settle */
#define AQ_CROSS_MS 4000u  /* big fish round trip: 100 anti + 3400 cross + 500 hold */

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
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256 + 8u)) * 128) / 127;
}

/* Sprite blit where each lit pixel must pass the Bayer threshold (fades). */
static void blit_dither(kso_canvas_t *c, int x, int y, int w, int h,
                        const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if ((rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7)))
                && bayer_on(x + i, y + j, level)) {
                kso_px(c, x + i, y + j, true);
            }
        }
    }
}

/* 5x3 fish body: row-major, MSB first, one byte per row. */
static const uint8_t FISH_SMALL[3] = { 0x60u, 0xF8u, 0x60u };
/* 7x5 bodies for the close-up fish: blunt head, tapered end where the tail fits. */
static const uint8_t FISH_BIG_HEAD_L[5] = { 0x70u, 0xF8u, 0xFCu, 0xF8u, 0x70u };
static const uint8_t FISH_BIG_HEAD_R[5] = { 0x1Cu, 0x3Eu, 0x7Eu, 0x3Eu, 0x1Cu };

static void fish_small(kso_canvas_t *c, int x, int y, bool right, int level, int wag) {
    blit_dither(c, x, y, 5, 3, FISH_SMALL, level);
    int hinge = right ? x - 1 : x + 5;             /* tail root sits behind the body */
    int tip = right ? hinge - 1 : hinge + 1;       /* tail fan */
    if (bayer_on(hinge, y + 1, level)) kso_px(c, hinge, y + 1, true);
    if (bayer_on(tip, y + wag, level)) kso_px(c, tip, y + wag, true);
    if (bayer_on(tip, y + 2 + wag, level)) kso_px(c, tip, y + 2 + wag, true);
}

static void fish_large(kso_canvas_t *c, int x, int y, bool right, int level, int wag) {
    blit_dither(c, x, y, 7, 5, right ? FISH_BIG_HEAD_R : FISH_BIG_HEAD_L, level);
    int hinge = right ? x - 1 : x + 7;
    int tip = right ? hinge - 2 : hinge + 2;
    for (int i = 1; i <= 3; i++) {
        if (bayer_on(hinge, y + i, level)) kso_px(c, hinge, y + i, true);
    }
    if (bayer_on(tip, y + wag, level)) kso_px(c, tip, y + wag, true);
    if (bayer_on(tip, y + 4 + wag, level)) kso_px(c, tip, y + 4 + wag, true);
    if (bayer_on(tip, y + 2 + wag, level)) kso_px(c, tip, y + 2 + wag, true);
}

/* One sweep direction = 200ms hold at the edge + 100ms anticipation
 * counter-move + 1600ms eased travel + 100ms settle (2000ms total).
 * HERO layer: ease_out decelerates into the far edge, a sine arc lifts the
 * fish mid-sweep, and the tail wags on a 100ms-delayed sine (follow-through). */
static void sweep(kso_canvas_t *c, uint32_t phase, int y, uint32_t t) {
    uint32_t cyc = phase % (2u * AQ_HALF_MS);
    bool right = cyc < AQ_HALF_MS;
    uint32_t local = right ? cyc : cyc - AQ_HALF_MS;
    int base = right ? -8 : AQ_TRACK - 8;
    int dir = right ? 1 : -1;
    int wag = kso_sin32((t - 100u) / 200u) / 85;   /* tail lags the body 100ms */
    int x = base;
    int arc = 0;
    if (local < 200u) {
        x = base;                                   /* hold: let the eye rest */
    } else if (local < 300u) {
        x = base - dir;                             /* anticipation: 1px counter-move */
    } else {
        int p = (int)((local - 300u) * 256u / 1600u);
        int e = ease_out(p);
        x = base + dir * (AQ_TRACK * e / 256);
        arc = kso_sin32((uint32_t)(p / 8)) * 3 / 127;   /* rise-and-fall arc */
    }
    fish_small(c, x, y + arc, right, 16, wag);
}

/* One strand: the base is planted, the tip leans on a sine scaled by height. */
static void weed(kso_canvas_t *c, uint32_t t, int x, int h, uint32_t seed) {
    for (int row = 0; row < h; row++) {
        int lean = kso_sin32(t / 400u + seed + (uint32_t)row * 3u) * row / (h * 32);
        kso_px(c, x + lean, AQ_SAND - 2 - row, true);
        if (row > h - 5) kso_px(c, x + lean + 1, AQ_SAND - 2 - row, true);
    }
}

/* Bubbles climb their own column and restart at the sand. SUPPORT layer:
 * columns start 100ms apart (stagger capped at 500ms) and climb times are
 * quantized to 100ms. The climb itself stays linear on purpose — buoyant
 * rise is a continuous loop, which the spec exempts from easing; the sine
 * wobble supplies the organic arc. */
static void bubbles(kso_canvas_t *c, uint32_t t, int count, int first_x, int step) {
    for (int i = 0; i < count; i++) {
        int col = first_x + i * step;
        int stagger = i * 100;
        if (stagger > 500) stagger = 500;
        uint32_t dur = 2400u + (uint32_t)i * 200u;
        uint32_t local = t + (uint32_t)stagger + (uint32_t)i * 300u;
        int by = AQ_SAND - 6 - (int)((local % dur) * 76u / dur);
        int wob = kso_sin32(t / 300u + (uint32_t)i * 7u) / 70;      /* +-1 px */
        kso_fill_circle(c, col + wob, by, 1, true);
    }
}

/* Sand: a solid crest plus a Bayer-dithered grain whose density drifts on a
 * slow sine (TEXTURE layer) — an organic shimmer instead of a modulo pattern. */
static void sand(kso_canvas_t *c, uint32_t t) {
    int level = 5 + kso_sin32(t / 2000u) * 3 / 127;   /* density 2..8 of 16 */
    kso_hline(c, 0, AQ_SAND, (int)KSO_WIDTH, true);
    for (int y = AQ_SAND + 2; y < AQ_SAND + 6; y++) {
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            if (bayer_on(x, y, level)) kso_px(c, x, y, true);
        }
    }
    /* pebbles resting on the crest */
    kso_fill_circle(c, 12, AQ_SAND - 1, 2, true);
    kso_fill_circle(c, 34, AQ_SAND, 1, true);
    kso_fill_circle(c, 50, AQ_SAND - 1, 2, true);
}

/* Surface: a two-pixel thick line whose height is a travelling sine. */
static void surface(kso_canvas_t *c, uint32_t t) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = 5 + kso_sin32(t / 300u + (uint32_t)x * 4u) * 3 / 127;
        kso_px(c, x, y, true);
        kso_px(c, x, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    weed(c, t, 8, 30, 1u);
    weed(c, t, 26, 24, 9u);
    weed(c, t, 45, 28, 17u);
    sand(c, t);
    bubbles(c, t, AQ_BUBBLES, 6, 10);

    /* two fish share the track, staggered 1000ms apart, each bobbing on its
     * own sine; the sweep itself adds the arc and the eased landing */
    sweep(c, t, 32 + kso_sin32(t / 500u) * 9 / 127, t);
    sweep(c, t + 1000u, 66 + kso_sin32(t / 600u + 9u) * 11 / 127, t);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    surface(c, t);
    bubbles(c, t, AQ_BUBBLES_BIG, 4, 8);

    /* HERO: the big fish crosses right to left on a 4000ms cycle — 100ms
     * anticipation dip, 3400ms ease_in_out crossing, 500ms off-screen hold.
     * It Bayer-fades while partially off-screen so it dissolves rather than
     * pops; the tail wags 100ms behind the body (follow-through). */
    uint32_t cyc = t % AQ_CROSS_MS;
    int wag = kso_sin32((t - 100u) / 200u) / 85;
    int x = 72;
    int y = 50 + kso_sin32(t / 400u) * 16 / 127;
    int level = 0;
    if (cyc < 100u) {
        y += 1;                                     /* anticipation: 1px dip */
    } else if (cyc < 3600u) {
        int p = (int)((cyc - 100u) * 256u / 3400u);
        int e = ease_in_out(p);
        x = 72 - 88 * e / 256;                      /* 72 -> -16 */
        level = 16;
        if (x > 57) level = (64 - x) * 16 / 7;      /* entering right edge */
        else if (x < 0) level = (x + 7) * 16 / 7;   /* leaving left edge */
    } else {
        x = -16;                                    /* 400ms hold off-screen left */
    }
    fish_large(c, x, y, false, level, wag);

    /* tank floor: dashes that slide, so the bottom never looks frozen */
    int phase = (int)((t / 100u) % 3u);
    for (int col = 1; col < 62; col++) {
        if (((col + phase) % 3) == 0) kso_px(c, col, 112, true);
    }

    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 118, "WPM", true);
    kso_draw_text(c, 26, 118, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
