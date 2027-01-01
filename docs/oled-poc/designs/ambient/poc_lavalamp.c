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
 *
 * Motion: ease-out family per MOTION_SPEC.md; every period is a multiple of
 *   100 ms (the fast wobble steps once per 100 ms frame — the fastest the
 *   hardware can show).
 *   HERO    — a surge every 6000 ms: one blob (rotating) crouches for 100 ms
 *             (anticipation, radius -2 px), swells +4 px on a 500 ms ease-out
 *             with a Bayer-dithered halo glow, holds 300 ms, then settles on
 *             a 400 ms ease-in-out. This glow is the single "wow" moment.
 *   SUPPORT — the remaining blobs follow the hero 100 ms apart (stagger and
 *             follow-through); all drift is sinusoidal (naturally eased).
 *   TEXTURE — wax specks and WPM bubbles rise on quantized loops and fade
 *             through Bayer dither as they climb; the glow floor is a soft
 *             dithered line instead of hard binary dots.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define LAVA_BLOBS 3
#define LAMP_BLOBS 5
#define GLINT_STEP 5
#define LAVA_CYCLE 6000u

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Sine drift: one full turn every `period` ms, scaled to +-amp px.
 * Sinusoidal motion is naturally eased — no linear interpolation. */
static int drift(uint32_t t, uint32_t period, uint32_t seed, int amp) {
    return kso_sin32(t / period + seed) * amp / 127;
}

/* +-amp jitter, one phase step per 100 ms frame (quantized to the hardware). */
static int fast_wobble(uint32_t t, uint32_t seed, int amp) {
    return kso_sin32(t / 100u + seed) * amp / 127;
}

/* Surge envelope in px; e = ms since this blob's surge start.
 * [0,100) anticipation -2, [100,600) ease-out expand -2 -> +4,
 * [600,900) hold +4, [900,1300) ease-in-out settle -> 0, else rest. */
static int surge_offset(uint32_t e) {
    if (e < 100u) return -2;                       /* anticipation frame */
    if (e < 600u) {                                /* hero expand, ease-out */
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -2 + (6 * t) / 256;
    }
    if (e < 900u) return 4;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {                               /* settle, ease-in-out */
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 4 - (4 * t) / 256;
    }
    return 0;
}

/* Glass highlight: dots down the inner wall, slowly sliding so the glass breathes. */
static void glint(kso_canvas_t *c, uint32_t t, int x, int y0, int h) {
    int slide = (int)((t / 100u) % (uint32_t)GLINT_STEP);
    for (int y = y0; y < y0 + h; y += GLINT_STEP) {
        kso_px(c, x, y + slide, true);
    }
}

/* Dithered halo ring around a surging blob (the hero glow). */
static void halo(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int a = 0; a < 16; a++) {
        int hx = cx + (r + 3) * kso_sin32((uint32_t)a * 2u) / 127;
        int hy = cy + (r + 3) * kso_sin32((uint32_t)a * 2u + 8u) / 127;
        px_dither(c, hx, hy, level);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t cyc = t % LAVA_CYCLE;
    uint32_t hero = (t / LAVA_CYCLE) % (uint32_t)LAVA_BLOBS;

    kso_round_rect(c, 10, 12, 44, 100, 16, true);          /* glass tube */
    glint(c, t, 14, 28, 70);

    for (int i = 0; i < LAVA_BLOBS; i++) {
        /* stagger: each blob surges 100 ms after the previous (follow-through) */
        uint32_t delay = (uint32_t)((i + LAVA_BLOBS - (int)hero) % LAVA_BLOBS) * 100u;
        uint32_t e = (cyc + LAVA_CYCLE - delay) % LAVA_CYCLE;
        int surge = surge_offset(e);
        /* slow orbit sets the resting place, the fast wobble keeps it alive */
        int r  = 10 + drift(t, 300u, (uint32_t)i * 13u, 3) + surge;   /* 5..17 */
        int cx = 32 + drift(t, 700u, (uint32_t)i * 11u, 20)
                    + fast_wobble(t, (uint32_t)i * 5u, 6);
        int cy = 72 + drift(t, 500u, (uint32_t)i * 7u, 40);
        /* keep the wax inside the glass instead of spilling over the outline */
        cx = clamp_int(cx, 12 + r, 52 - r);
        cy = clamp_int(cy, 14 + r, 110 - r);
        kso_fill_circle(c, cx, cy, r, true);
        if (surge > 0) halo(c, cx, cy, r, surge * 3);   /* hero glow (wow) */
    }

    /* two necks that climb from the top blob and pinch off again */
    for (int i = 0; i < 2; i++) {
        int nx = 24 + i * 14 + fast_wobble(t, (uint32_t)i * 15u, 3);
        int ny = 34 + (int)((t / 200u + (uint32_t)i * 21u) % 22u);
        kso_fill_circle(c, nx, ny, 2, true);
    }

    /* wax specks riding the heat column: quantized rise, Bayer fade (TEXTURE) */
    for (int i = 0; i < 4; i++) {
        uint32_t p = (t / (100u + (uint32_t)i * 100u) + (uint32_t)i * 27u) % 70u;
        int sx = 22 + i * 7 + fast_wobble(t, (uint32_t)i * 9u, 2);
        int sy = 100 - (int)p;
        px_dither(c, sx, sy, 16 - (int)(p * 16u / 70u));
    }

    kso_fill_round_rect(c, 6, 114, 52, 12, 5, true);
    kso_draw_text_centered(c, 32, 116, "LAVA", false);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t cyc = t % LAVA_CYCLE;
    uint32_t hero = (t / LAVA_CYCLE) % (uint32_t)LAMP_BLOBS;

    kso_round_rect(c, 14, 6, 36, 104, 13, true);           /* taller, narrower lamp */
    glint(c, t, 17, 22, 78);

    for (int i = 0; i < LAMP_BLOBS; i++) {
        /* stagger: 100 ms per blob, 400 ms total (within the 500 ms cap) */
        uint32_t delay = (uint32_t)((i + LAMP_BLOBS - (int)hero) % LAMP_BLOBS) * 100u;
        uint32_t e = (cyc + LAVA_CYCLE - delay) % LAVA_CYCLE;
        int surge = surge_offset(e);
        /* five blobs ride one vertical sine track, each offset by a step */
        int r  = 6 + drift(t, 300u, (uint32_t)i * 5u, 2) + surge;     /* 2..12 */
        int cy = 56 + drift(t, 600u, (uint32_t)i * 6u, 42);
        int cx = 32 + drift(t, 400u, (uint32_t)i * 9u, 12)
                    + fast_wobble(t, (uint32_t)i * 7u, 4);
        cx = clamp_int(cx, 16 + r, 47 - r);
        cy = clamp_int(cy, 8 + r, 108 - r);
        kso_fill_circle(c, cx, cy, r, true);
        if (surge > 0) halo(c, cx, cy, r, surge * 3);
    }

    /* glow floor: soft dithered line whose bright phase drifts (TEXTURE) */
    int phase = (int)((t / 100u) % 4u);
    for (int x = 3; x < 61; x++) {
        px_dither(c, x, 113, ((x + phase) & 3) == 0 ? 16 : 5);
    }

    /* base plate with two feet: the lamp stands on it */
    kso_hline(c, 18, 118, 28, true);
    kso_vline(c, 16, 120, 4, true);
    kso_vline(c, 47, 120, 4, true);

    /* wpm bubbles: one more bubble per 22 wpm, capped at four; each rises on
     * a quantized loop and fades through Bayer dither as it climbs */
    int nb = 1 + (int)s->wpm / 22;
    if (nb > 4) nb = 4;
    for (int i = 0; i < nb; i++) {
        uint32_t p = (t / (100u + (uint32_t)i * 100u) + (uint32_t)i * 19u) % 74u;
        int bx = 24 + i * 6 + fast_wobble(t, (uint32_t)i * 12u, 2);
        int by = 100 - (int)p;
        px_dither(c, bx, by, 16 - (int)(p * 16u / 74u));
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
