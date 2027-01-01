// Animation: always
/*
 * PoC 57 — "Lotus of Life" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated ring of equal circles, inspired by Torus/lotusOf_life.py
 * in AaricaMatrix/TurtleAnimations: circle centers sit on a slowly rotating
 * ring and the circle radius breathes with a slow pulse. Angles are 32-step
 * kso_sin32 phases driven by now_ms, so every frame is deterministic.
 *
 * Left:  16 small circles on a rotating ring (radius ~20), radius pulsing.
 * Right: vesica-petal lotus — 12 larger circles on a ring whose outlines pass
 *        through the center — plus a rotation degree readout.
 *
 * Motion: ease-out family per MOTION_SPEC.md, all durations multiples of 100 ms.
 *   HERO    — the periodic bloom (4000 ms cycle): 1-frame (100 ms) anticipation
 *             where the ring contracts 2 px, then a 500 ms ease-out expand to
 *             +6 px, a 300 ms hold, and a 400 ms ease-in-out settle. The bloom
 *             sweeps around the ring in staggered groups 100 ms apart
 *             (follow-through: the last group settles 300 ms after the first).
 *   SUPPORT — continuous ring rotation (linear is correct for a continuous
 *             loop) plus a 6.4 s sinusoidal radius breath.
 *   TEXTURE — fixed background stars twinkling through 4x4 Bayer dither.
 *   Restraint: the bloom is the single "wow" moment; everything else holds
 *   still or drifts subliminally.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle (enters/landings) */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve (repositions/settles) */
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

/* Midpoint circle outline (the SDK only ships a filled circle). */
static void circle_o(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    if (r <= 0) { kso_px(c, cx, cy, on); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        kso_px(c, cx + x, cy + y, on); kso_px(c, cx + y, cy + x, on);
        kso_px(c, cx - y, cy + x, on); kso_px(c, cx - x, cy + y, on);
        kso_px(c, cx - x, cy - y, on); kso_px(c, cx - y, cy - x, on);
        kso_px(c, cx + y, cy - x, on); kso_px(c, cx + x, cy - y, on);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

#define LOTUS_CYCLE 4000u

/* Bloom envelope in px; e = ms since this group's bloom start.
 * Frame-quantized (100 ms): [0,100) anticipation -2 px, [100,600) ease-out
 * expand -2 -> +6, [600,900) hold +6, [900,1300) ease-in-out settle -> 0. */
static int bloom_offset(uint32_t e) {
    if (e < 100u) return -2;                       /* anticipation frame */
    if (e < 600u) {                                /* hero expand, ease-out */
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -2 + (8 * t) / 256;
    }
    if (e < 900u) return 6;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {                               /* settle, ease-in-out */
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 6 - (6 * t) / 256;
    }
    return 0;
}

static void fmt3(char *buf, unsigned v) {
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
}

/* TEXTURE: fixed stars twinkling through Bayer dither (subliminal layer). */
static void star_texture(kso_canvas_t *c, uint32_t now) {
    for (int i = 0; i < 10; i++) {
        int x = (i * 37 + 11) % 64;
        int y = (i * 53 + 7) % 128;
        int level = 8 + (kso_sin32(now / 200u + (uint32_t)i * 3u) * 8) / 127;
        px_dither(c, x, y, level);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t base = (now / 100u) & 31u;        /* continuous rotation loop */
    uint32_t cyc = now % LOTUS_CYCLE;
    int breathe = kso_sin32(now / 200u) / 42;  /* 6.4 s breath, -3..3 px */

    star_texture(c, now);

    for (int i = 0; i < 16; i++) {
        uint32_t ph = base + (uint32_t)i * 2u;   /* 16 circles, 22.5 deg apart */
        /* stagger: 4 groups of 4, 100 ms apart, radiating around the ring */
        uint32_t delay = (uint32_t)(i / 4) * 100u;
        uint32_t e = (cyc + LOTUS_CYCLE - delay) % LOTUS_CYCLE;
        int bloom = bloom_offset(e);
        int ring_r = 20 + bloom;
        int r = 7 + breathe + bloom / 2;
        if (r < 2) r = 2;
        int cx = 32 + ring_r * kso_sin32(ph + 8u) / 127;
        int cy = 60 + ring_r * kso_sin32(ph) / 127;
        circle_o(c, cx, cy, r, true);
    }
    kso_fill_circle(c, 32, 60, 3, true);
    kso_draw_text_centered(c, 32, 2, "LOTUS", true);
    char b[4];
    fmt3(b, base * 45u / 4u);                     /* phase steps -> degrees */
    kso_draw_text(c, 8, 118, "ROT", true);
    kso_draw_text(c, 32, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t base = (now / 200u) & 31u;        /* slower continuous turn */
    uint32_t cyc = now % LOTUS_CYCLE;
    int breathe = kso_sin32(now / 200u + 7u) / 48;  /* 13..17 px petals */

    star_texture(c, now);

    for (int i = 0; i < 12; i++) {
        uint32_t ph = base + (uint32_t)((i * 8) / 3); /* 12 circles on the ring */
        /* stagger: 4 groups of 3, 100 ms apart */
        uint32_t delay = (uint32_t)(i / 3) * 100u;
        uint32_t e = (cyc + LOTUS_CYCLE - delay) % LOTUS_CYCLE;
        int bloom = bloom_offset(e);
        int ring_r = 15 + bloom / 2;
        int cr = 15 + breathe + bloom / 2;
        if (cr < 3) cr = 3;
        int cx = 32 + ring_r * kso_sin32(ph + 8u) / 127;
        int cy = 62 + ring_r * kso_sin32(ph) / 127;
        circle_o(c, cx, cy, cr, true);            /* outline passes near center */
    }
    kso_fill_circle(c, 32, 62, 2, true);
    kso_draw_text_centered(c, 32, 2, "VESICA", true);
    char b[4];
    fmt3(b, base * 45u / 4u);
    kso_draw_text(c, 8, 118, "ROT", true);
    kso_draw_text(c, 32, 118, b, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
