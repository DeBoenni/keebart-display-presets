// Animation: balanced
/*
 * PoC 6 — "Cherry Blossom" (OLED 64x128, Sofle Choc Pro).
 *
 * Hanami scene, fully deterministic from now_ms: the renderer keeps no
 * persistent state at all, so the same (state, now_ms) always produces the
 * same frame. Balanced mode: a gentle continuous petal fall; typing wind
 * (wpm) widens the horizontal sway of every petal, and a fresh keypress
 * sends a gust through the scene.
 *
 * Left:  dark branch entering from the top-right (4 line segments) with
 *        three five-petal blossom clusters on it, twelve falling petals
 *        and a "SAKURA" label at the bottom.
 * Right: torii gate silhouette rising from the ground line in front of a
 *        denser petal fall (16), a WIND gauge driven by wpm, and the
 *        layer name at the top.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the keypress gust — the whole scene freezes for 100 ms
 *            (anticipation), then petals sweep sideways up to 6px on
 *            ease_out over 500 ms and settle back on ease_in_out over
 *            300 ms (follow-through); gust direction alternates per press.
 *   SUPPORT: petal fall — per-petal durations 5000..8000 ms on an ease_in
 *            gravity curve, figure-eight flutter from two detuned sines,
 *            and Bayer-dithered fades at both wrap edges.
 *   TEXTURE: blossom clusters bob 1px on slow sines with a 100 ms stagger
 *            (0/100/200 ms); the layer marquee scrolls (continuous loop).
 *   Anchor:  branch, torii gate, SAKURA label and WIND gauge hold still
 *            (restraint; telemetry gets no overshoot).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

#define SAKURA_PETALS_LEFT 12
#define SAKURA_PETALS_RIGHT 16

/* Knuth-style hash with a per-half salt: the two halves get their own
 * petal fields, related but not mirrored. */
static uint32_t petal_hash(int i, uint32_t salt) {
    uint32_t h = (uint32_t)i * 2654435761u + 1103515245u + salt;
    h ^= h >> 13;
    return h;
}

/* Scene time with the anticipation freeze: for 100 ms after a keypress the
 * whole scene holds still, then resumes on a constant -100 ms offset. */
static uint32_t scene_time(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    return s->now_ms - (age < 100u ? age : 100u);
}

/* Falling petals. Per petal i, hashed from i:
 *   dur  = 5000..8000 ms per full fall (multiple of 1000 ms)
 *   y    = -6 + ease_in(progress) * 140        -> gravity-accelerated fall
 *   x    = seed + wpm-sized sway + flutter sine + keypress gust
 * Even petals are 2x2 dots, odd petals are 3x2 oblongs; both ends of the
 * fall fade out on a Bayer dither so petals dissolve instead of popping. */
static void petals(kso_canvas_t *c, const kso_state_t *s, int count, uint32_t salt) {
    uint32_t t = scene_time(s);
    uint32_t age = s->now_ms - s->last_press_ms;
    int amp = 6 + (int)s->wpm / 8;
    /* gust envelope: 0 -> 6 px on ease_out (500 ms), back to 0 on
     * ease_in_out (300 ms); direction alternates per press */
    int gust = 0;
    if (age >= 100u && age < 600u)
        gust = (ease_out((int)((age - 100u) * 256u / 500u)) * 6) / 256;
    else if (age >= 600u && age < 900u)
        gust = 6 - (ease_in_out((int)((age - 600u) * 256u / 300u)) * 6) / 256;
    int gdir = ((s->last_press_ms / 100u) & 1u) != 0u ? 1 : -1;
    for (int i = 0; i < count; i++) {
        uint32_t h = petal_hash(i, salt);
        uint32_t dur = 5000u + (uint32_t)((h >> 11) & 3u) * 1000u;
        uint32_t ph = (t + (h >> 4) % dur) % dur;
        int prog = ease_in((int)(ph * 256u / dur));
        int y = -6 + (prog * 140) / 256;                  /* -6..134 */
        int x = 6 + (int)((h >> 19) % 52u)
              + kso_sin32(t / 700u + (uint32_t)i * 5u) * amp / 127
              + kso_sin32(t / 300u + (uint32_t)i * 7u) * 2 / 127
              + gust * gdir;
        if (x < 0) x = 0;
        if (x > 61) x = 61;                            /* keep petals inside */
        int level = 16;
        if (y < 6) level = (y + 6) * 16 / 12;
        else if (y > 122) level = (134 - y) * 16 / 12;
        if (level > 16) level = 16;
        if (level < 0) level = 0;
        if ((i & 1) == 0) {
            dpx(c, x, y, level);
            dpx(c, x + 1, y, level);
            dpx(c, x, y + 1, level);
            dpx(c, x + 1, y + 1, level);
        } else {
            for (int k = 0; k < 3; k++) {
                dpx(c, x + k, y, level);
                dpx(c, x + k, y + 1, level);
            }
        }
    }
}

/* Dark branch entering from the top-right: three main segments + a twig. */
static void branch(kso_canvas_t *c) {
    static const int8_t SEG[4][4] = {
        {63, 1, 54, 10},   /* enters at the top-right edge */
        {54, 10, 46, 23},
        {46, 23, 29, 41},
        {46, 23, 55, 30},  /* twig off the elbow */
    };
    for (int i = 0; i < 4; i++)
        kso_line(c, SEG[i][0], SEG[i][1], SEG[i][2], SEG[i][3], true);
}

/* One blossom cluster: five petal circles around a center dot. */
static void blossom(kso_canvas_t *c, int cx, int cy) {
    static const int8_t PETAL_OFF[5][2] = {
        {0, -4}, {4, -1}, {2, 3}, {-2, 3}, {-4, -1}
    };
    for (int p = 0; p < 5; p++)
        kso_fill_circle(c, cx + PETAL_OFF[p][0], cy + PETAL_OFF[p][1], 2, true);
    kso_fill_circle(c, cx, cy, 1, true);
}

/* Torii gate silhouette: two pillars, two stacked crossbeams, center strut,
 * base stones and a ground line. All filled, drawn over the petals. */
static void torii(kso_canvas_t *c) {
    kso_fill_rect(c, 0, 54, 5, 2, true);    /* upturned eave caps */
    kso_fill_rect(c, 59, 54, 5, 2, true);
    kso_fill_rect(c, 2, 56, 60, 6, true);   /* kasagi: top crossbeam */
    kso_fill_rect(c, 30, 62, 4, 10, true);  /* gakuzuka: center strut */
    kso_fill_rect(c, 8, 72, 48, 5, true);  /* nuki: second crossbeam */
    kso_fill_rect(c, 12, 64, 6, 50, true);  /* pillars */
    kso_fill_rect(c, 46, 64, 6, 50, true);
    kso_fill_rect(c, 10, 113, 9, 2, true);  /* base stones */
    kso_fill_rect(c, 45, 113, 9, 2, true);
    kso_hline(c, 2, 115, 60, true);        /* ground */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = scene_time(s);
    branch(c);
    /* blossom clusters bob 1px on slow sines, 100 ms stagger (0/100/200) */
    static const int8_t BL[3][2] = {{54, 10}, {46, 23}, {29, 41}};
    for (int i = 0; i < 3; i++) {
        int bob = kso_sin32((t + (uint32_t)i * 100u) / 800u) / 127;
        blossom(c, BL[i][0], BL[i][1] + bob);
    }
    petals(c, s, SAKURA_PETALS_LEFT, 0x51u);
    kso_draw_text_centered(c, 32, 118, "SAKURA", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    petals(c, s, SAKURA_PETALS_RIGHT, 0xE7u);
    torii(c);
    /* WIND gauge: 100 wpm fills the bar (telemetry, no overshoot) */
    kso_draw_text(c, 2, 119, "WIND", true);
    kso_rect(c, 28, 118, 34, 8, true);
    int fill = ((int)s->wpm * 32) / 100;
    if (fill > 32) fill = 32;
    if (fill > 0) kso_fill_rect(c, 29, 119, fill, 6, true);
    kso_draw_marquee_centered(c, 0, 64, 2, s->layer_name, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
