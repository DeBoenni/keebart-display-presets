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
 */
#include "oled_canvas.h"

#define AQ_BUBBLES 6
#define AQ_BUBBLES_BIG 8
#define AQ_TRACK 80
#define AQ_SAND 104

/* 5x3 fish body: row-major, MSB first, one byte per row. */
static const uint8_t FISH_SMALL[3] = { 0x60u, 0xF8u, 0x60u };
/* 7x5 bodies for the close-up fish: blunt head, tapered end where the tail fits. */
static const uint8_t FISH_BIG_HEAD_L[5] = { 0x70u, 0xF8u, 0xFCu, 0xF8u, 0x70u };
static const uint8_t FISH_BIG_HEAD_R[5] = { 0x1Cu, 0x3Eu, 0x7Eu, 0x3Eu, 0x1Cu };

static void fish_small(kso_canvas_t *c, int x, int y, bool right) {
    kso_blit_mask(c, x, y, 5, 3, FISH_SMALL, true);
    int hinge = right ? x - 1 : x + 5;             /* tail root sits behind the body */
    int tip = right ? hinge - 1 : hinge + 1;       /* tail fan */
    kso_px(c, hinge, y + 1, true);
    kso_px(c, tip, y, true);
    kso_px(c, tip, y + 2, true);
}

static void fish_large(kso_canvas_t *c, int x, int y, bool right) {
    kso_blit_mask(c, x, y, 7, 5, right ? FISH_BIG_HEAD_R : FISH_BIG_HEAD_L, true);
    int hinge = right ? x - 1 : x + 7;
    int tip = right ? hinge - 2 : hinge + 2;
    kso_vline(c, hinge, y + 1, 3, true);
    kso_px(c, tip, y, true);
    kso_px(c, tip, y + 4, true);
    kso_px(c, tip, y + 2, true);
}

/* 80 px track: the first half sweeps right, the second half sweeps back. */
static void sweep(kso_canvas_t *c, uint32_t phase, int y) {
    int t = (int)((phase / 22u) % (uint32_t)AQ_TRACK);
    bool right = t < AQ_TRACK / 2;
    int x = right ? t * 2 - 8 : (AQ_TRACK - 8) - (t - AQ_TRACK / 2) * 2;
    fish_small(c, x, y, right);
}

/* One strand: the base is planted, the tip leans on a sine scaled by height. */
static void weed(kso_canvas_t *c, uint32_t t, int x, int h, uint32_t seed) {
    for (int row = 0; row < h; row++) {
        int lean = kso_sin32(t / 420u + seed + (uint32_t)row * 3u) * row / (h * 32);
        kso_px(c, x + lean, AQ_SAND - 2 - row, true);
        if (row > h - 5) kso_px(c, x + lean + 1, AQ_SAND - 2 - row, true);
    }
}

/* Bubbles climb their own column and restart at the sand; every track is fixed. */
static void bubbles(kso_canvas_t *c, uint32_t t, int count, int first_x, int step) {
    for (int i = 0; i < count; i++) {
        int col = first_x + i * step;
        int by = AQ_SAND - 6 - (int)((t / (60u + (uint32_t)i * 11u) + (uint32_t)i * 31u) % 76u);
        int wob = kso_sin32(t / 260u + (uint32_t)i * 7u) / 70;      /* +-1 px */
        kso_fill_circle(c, col + wob, by, 1, true);
    }
}

/* Sand: a solid crest plus a dither whose phase drifts, so the grain shimmers. */
static void sand(kso_canvas_t *c, uint32_t t) {
    uint32_t phase = (t / 140u) % 3u;
    kso_hline(c, 0, AQ_SAND, (int)KSO_WIDTH, true);
    for (int y = AQ_SAND + 2; y < AQ_SAND + 6; y++) {
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            if (((uint32_t)(x + y * 3) + phase) % 3u == 0u) kso_px(c, x, y, true);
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

    /* two fish share the track, offset in phase, each bobbing on its own sine */
    sweep(c, t, 32 + kso_sin32(t / 480u) * 9 / 127);
    sweep(c, t + 900u, 66 + kso_sin32(t / 610u + 9u) * 11 / 127);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    surface(c, t);
    bubbles(c, t, AQ_BUBBLES_BIG, 4, 8);

    /* the big fish crosses right to left, bobbing twice as deep as the small ones */
    int x = 72 - (int)((t / 18u) % 88u);
    int y = 50 + kso_sin32(t / 430u) * 16 / 127;
    fish_large(c, x, y, false);

    /* tank floor: dashes that slide, so the bottom never looks frozen */
    int phase = (int)((t / 80u) % 3u);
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
