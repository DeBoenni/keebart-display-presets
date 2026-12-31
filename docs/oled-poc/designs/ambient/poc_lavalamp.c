// Animation: always
/*
 * PoC 6 — "Lava Lamp" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Wax blobs drift inside a glass tube,
 * merging where they touch and splitting when they part again. Every position
 * comes from now_ms, so the same clock always paints the same frame.
 *
 * Left:  tall tube, three merging blobs, "LAVA" base bar.
 * Right: narrow lamp, five blobs on a vertical track, glow floor, WPM bubbles.
 */
#include "oled_canvas.h"

#define LAVA_BLOBS 3
#define LAMP_BLOBS 5
#define GLINT_STEP 5

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Sine drift: one full turn every `period` ms, scaled to +-amp px. */
static int drift(uint32_t t, uint32_t period, uint32_t seed, int amp) {
    return kso_sin32(t / period + seed) * amp / 127;
}

/* +-amp jitter, one full turn every 40*32 ms: the term that moves every frame. */
static int fast_wobble(uint32_t t, uint32_t seed, int amp) {
    return kso_sin32(t / 40u + seed) * amp / 127;
}

/* Glass highlight: dots down the inner wall, slowly sliding so the glass breathes. */
static void glint(kso_canvas_t *c, uint32_t t, int x, int y0, int h) {
    int slide = (int)((t / 90u) % (uint32_t)GLINT_STEP);
    for (int y = y0; y < y0 + h; y += GLINT_STEP) {
        kso_px(c, x, y + slide, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    kso_round_rect(c, 10, 12, 44, 100, 16, true);          /* glass tube */
    glint(c, t, 14, 28, 70);

    for (int i = 0; i < LAVA_BLOBS; i++) {
        /* slow orbit sets the resting place, the fast wobble keeps it alive */
        int r  = 10 + drift(t, 300u, (uint32_t)i * 13u, 3);            /* 7..13 */
        int cx = 32 + drift(t, 700u, (uint32_t)i * 11u, 20)
                    + fast_wobble(t, (uint32_t)i * 5u, 6);
        int cy = 72 + drift(t, 520u, (uint32_t)i * 7u, 40);
        /* keep the wax inside the glass instead of spilling over the outline */
        cx = clamp_int(cx, 12 + r, 52 - r);
        cy = clamp_int(cy, 14 + r, 110 - r);
        kso_fill_circle(c, cx, cy, r, true);
    }

    /* two necks that climb from the top blob and pinch off again */
    for (int i = 0; i < 2; i++) {
        int nx = 24 + i * 14 + fast_wobble(t, (uint32_t)i * 15u, 3);
        int ny = 34 + (int)((t / 190u + (uint32_t)i * 21u) % 22u);
        kso_fill_circle(c, nx, ny, 2, true);
    }

    /* wax specks riding the heat column between the blobs */
    for (int i = 0; i < 4; i++) {
        int sx = 22 + i * 7 + fast_wobble(t, (uint32_t)i * 9u, 2);
        int sy = 100 - (int)((t / (70u + (uint32_t)i * 11u) + (uint32_t)i * 27u) % 70u);
        kso_px(c, sx, sy, true);
    }

    kso_fill_round_rect(c, 6, 114, 52, 12, 5, true);
    kso_draw_text_centered(c, 32, 116, "LAVA", false);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    kso_round_rect(c, 14, 6, 36, 104, 13, true);           /* taller, narrower lamp */
    glint(c, t, 17, 22, 78);

    for (int i = 0; i < LAMP_BLOBS; i++) {
        /* five blobs ride one vertical sine track, each offset by a step */
        int r  = 6 + drift(t, 260u, (uint32_t)i * 5u, 2);              /* 4..8 */
        int cy = 56 + drift(t, 560u, (uint32_t)i * 6u, 42);
        int cx = 32 + drift(t, 380u, (uint32_t)i * 9u, 12)
                    + fast_wobble(t, (uint32_t)i * 7u, 4);
        cx = clamp_int(cx, 16 + r, 47 - r);
        cy = clamp_int(cy, 8 + r, 108 - r);
        kso_fill_circle(c, cx, cy, r, true);
    }

    /* glow floor: a dotted line whose phase drifts, so the light moves */
    int phase = (int)((t / 70u) % 4u);
    for (int x = 3; x < 61; x++) {
        if (((x + phase) & 3) == 0) kso_px(c, x, 113, true);
    }

    /* base plate with two feet: the lamp stands on it */
    kso_hline(c, 18, 118, 28, true);
    kso_vline(c, 16, 120, 4, true);
    kso_vline(c, 47, 120, 4, true);

    /* wpm bubbles: one more bubble per 22 wpm, capped at four */
    int nb = 1 + (int)s->wpm / 22;
    if (nb > 4) nb = 4;
    for (int i = 0; i < nb; i++) {
        int bx = 24 + i * 6 + fast_wobble(t, (uint32_t)i * 12u, 2);
        int by = 100 - (int)((t / (50u + (uint32_t)i * 17u) + (uint32_t)i * 19u) % 74u);
        kso_fill_circle(c, bx, by, 1, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
