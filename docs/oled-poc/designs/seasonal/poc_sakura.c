// Animation: balanced
/*
 * PoC 6 — "Cherry Blossom" (OLED 64x128, Sofle Choc Pro).
 *
 * Hanami scene, fully deterministic from now_ms: the renderer keeps no
 * persistent state at all, so the same (state, now_ms) always produces the
 * same frame. Balanced mode: a gentle continuous petal fall; typing wind
 * (wpm) widens the horizontal sway of every petal.
 *
 * Left:  dark branch entering from the top-right (4 line segments) with
 *        three five-petal blossom clusters on it, twelve falling petals
 *        and a "SAKURA" label at the bottom.
 * Right: torii gate silhouette rising from the ground line in front of a
 *        denser petal fall (16), a WIND gauge driven by wpm, and the
 *        layer name at the top.
 */
#include "oled_canvas.h"

#define SAKURA_PETALS_LEFT 12
#define SAKURA_PETALS_RIGHT 16

/* Knuth-style hash with a per-half salt: the two halves get their own
 * petal fields, related but not mirrored. */
static uint32_t petal_hash(int i, uint32_t salt) {
    uint32_t h = (uint32_t)i * 2654435761u + 1103515245u + salt;
    h ^= h >> 13;
    return h;
}

/* Falling petals. Per petal i, hashed from i:
 *   y = (seed_y + now_ms / (25 + hash_speed)) % 128   -> constant fall speed
 *   x = seed_x + sin(now_ms/700 + i*5) * (6+wpm/8)/127 -> wpm-sized sway
 * Even petals are 2x2 dots, odd petals are 3x2 oblongs. */
static void petals(kso_canvas_t *c, const kso_state_t *s, int count, uint32_t salt) {
    int amp = 6 + (int)s->wpm / 8;
    for (int i = 0; i < count; i++) {
        uint32_t h = petal_hash(i, salt);
        int seed_y = (int)((h >> 4) & 127u);
        int speed = 25 + (int)((h >> 11) & 23u);        /* 25..48 ms per pixel */
        int seed_x = 6 + (int)((h >> 19) % 52u);        /* 6..57 */
        int y = (seed_y + (int)(s->now_ms / (uint32_t)speed)) % 128;
        int x = seed_x + kso_sin32(s->now_ms / 700u + (uint32_t)i * 5u) * amp / 127;
        if (x < 0) x = 0;
        if (x > 61) x = 61;                            /* keep 3px petals inside */
        if ((i & 1) == 0) kso_fill_rect(c, x, y, 2, 2, true);
        else kso_fill_rect(c, x, y, 3, 2, true);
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
    branch(c);
    blossom(c, 54, 10);
    blossom(c, 46, 23);
    blossom(c, 29, 41);
    petals(c, s, SAKURA_PETALS_LEFT, 0x51u);
    kso_draw_text_centered(c, 32, 118, "SAKURA", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    petals(c, s, SAKURA_PETALS_RIGHT, 0xE7u);
    torii(c);
    /* WIND gauge: 100 wpm fills the bar. */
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
