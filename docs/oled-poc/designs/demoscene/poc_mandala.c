// Animation: balanced
/*
 * PoC 61 — "Orbital Flower Mandala" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced cadence. Petals are drawn with a tiny integer turtle, inspired by
 * legacy/orbital_flower_pattern.py in AaricaMatrix/TurtleAnimations: each
 * petal is draw(ang, n) = circle(5+n, 90); left(ang); circle(5+n, 60) — two
 * arcs of the same radius with a kink between them. Here a ring of petals
 * rotates slowly around the center; phases come from now_ms.
 *
 * Left:  8 petals radiating from the center, slow rotation, petal count.
 * Right: the flower on a larger offset ring, plus live WPM and petal count.
 *
 * Motion: rotation quantized to 200 ms per phase step (~6.4 s/turn). Hero:
 * the blooming petals. Support: center dot, WPM readout, petal count.
 * Texture: Bayer-dithered ghost petals one rotation step (200 ms) behind
 * the solid flower (follow-through trail). Stagger: each petal's radius
 * pulse is phase-offset 100 ms per petal, capped at 500 ms (k % 5) — a
 * ripple travelling around the ring instead of lockstep breathing.
 * Anticipation + follow-through: every 4000 ms the whole flower pulls in
 * 1 px for 100 ms (wind-up), blooms out with ease-out-back (overshoot),
 * then settles with ease-out over 300 ms — the single "wow" moment.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

typedef struct { int x, y; uint32_t h; } pen_t;

/* One arc: sweep in 32-step units (signed); chord per step ~ r/5.
 * level 16 = solid; lower = Bayer-dithered (ghost trail). */
static void pen_arc(kso_canvas_t *c, pen_t *p, int r, int sweep, int level) {
    int n = sweep < 0 ? -sweep : sweep;
    int chord = r / 5;
    if (chord < 1) chord = 1;
    for (int i = 0; i < n; i++) {
        p->h = (p->h + (sweep < 0 ? 31u : 1u)) & 31u;
        int dx = kso_sin32(p->h + 8u) * chord / 127;
        int dy = kso_sin32(p->h) * chord / 127;
        if (level >= 16) kso_line(c, p->x, p->y, p->x + dx, p->y + dy, true);
        else kmo_line_d(c, p->x, p->y, p->x + dx, p->y + dy, level);
        p->x += dx;
        p->y += dy;
    }
}

static void fmt3(char *buf, unsigned v) {
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
}

/* Bloom beat every 4000 ms: 100 ms anticipation pull-in (-1 px), ease-
 * out-back bloom (overshoot to +1), ease-out settle back to 0. */
static int bloom_offset(uint32_t now) {
    uint32_t beat = now % 4000u;
    if (beat < 100u) return -1;
    if (beat < 400u) return -1 + 2 * kmo_ease_out_back(beat - 100u, 300u) / 1000;
    if (beat < 700u) return 1 - kmo_ease_out(beat - 400u, 300u) / 1000;
    return 0;
}

/* One petal: two arcs with a kink, at Bayer density `level`. */
static void mandala_petal(kso_canvas_t *c, int px, int py, uint32_t ph,
                          int r, int kink, int sweep2, int level) {
    pen_t p;
    p.x = px; p.y = py; p.h = ph;
    pen_arc(c, &p, r, 8, level);                       /* circle(5+n, 90) */
    p.h = (p.h + (uint32_t)kink) & 31u;                /* left(ang) */
    pen_arc(c, &p, r, sweep2, level);                  /* circle(5+n, 60) */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rot = (s->now_ms / 200u) & 31u;          /* ~6.4 s/turn */
    int bloom = bloom_offset(s->now_ms);
    /* Follow-through: ghost petals one rotation step behind, dithered. */
    uint32_t grot = (rot + 31u) & 31u;
    for (int k = 0; k < 8; k++) {
        int gpulse = kso_sin32((s->now_ms + (uint32_t)(k % 5) * 100u) / 200u) / 64;
        int gr = 11 + (k & 1) * 3 + gpulse + bloom;
        mandala_petal(c, 32, 58, grot + (uint32_t)k * 4u, gr, 6 + (k & 3), 5, 5);
    }
    for (int k = 0; k < 8; k++) {
        /* Staggered ripple: pulse phase offset 100 ms per petal, cap 500 ms. */
        int pulse = kso_sin32((s->now_ms + (uint32_t)(k % 5) * 100u) / 200u) / 64;
        int r = 11 + (k & 1) * 3 + pulse + bloom;
        mandala_petal(c, 32, 58, rot + (uint32_t)k * 4u, r, 6 + (k & 3), 5, 16);
    }
    kso_fill_circle(c, 32, 58, 3, true);
    kso_draw_text_centered(c, 32, 2, "MANDALA", true);
    kso_draw_text_centered(c, 32, 118, "P 08", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rot = (s->now_ms / 200u) & 31u;
    int bloom = bloom_offset(s->now_ms);
    uint32_t grot = (rot + 31u) & 31u;
    for (int k = 0; k < 8; k++) {
        uint32_t gph = grot + (uint32_t)k * 4u;
        int gpulse = kso_sin32((s->now_ms + (uint32_t)(k % 5) * 100u) / 200u + 9u) / 64;
        int gr = 10 + (k & 1) * 2 + gpulse + bloom;
        mandala_petal(c, 32 + 7 * kso_sin32(gph + 8u) / 127,
                      56 + 7 * kso_sin32(gph) / 127, gph, gr, 10, 6, 5);
    }
    for (int k = 0; k < 8; k++) {
        uint32_t ph = rot + (uint32_t)k * 4u;
        int pulse = kso_sin32((s->now_ms + (uint32_t)(k % 5) * 100u) / 200u + 9u) / 64;
        int r = 10 + (k & 1) * 2 + pulse + bloom;
        mandala_petal(c, 32 + 7 * kso_sin32(ph + 8u) / 127,
                      56 + 7 * kso_sin32(ph) / 127, ph, r, 10, 6, 16);
    }
    kso_fill_circle(c, 32, 56, 4, true);
    char b[4];
    fmt3(b, s->wpm);
    kso_draw_text_centered(c, 32, 2, "FLOWER", true);
    kso_draw_text(c, 2, 106, "WPM", true);
    kso_draw_text(c, 26, 106, b, true);
    kso_draw_text_centered(c, 32, 118, "P 08", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
