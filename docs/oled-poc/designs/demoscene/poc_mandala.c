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
 */
#include "oled_canvas.h"

typedef struct { int x, y; uint32_t h; } pen_t;

/* One arc: sweep in 32-step units (signed); chord per step ~ r/5. */
static void pen_arc(kso_canvas_t *c, pen_t *p, int r, int sweep) {
    int n = sweep < 0 ? -sweep : sweep;
    int chord = r / 5;
    if (chord < 1) chord = 1;
    for (int i = 0; i < n; i++) {
        p->h = (p->h + (sweep < 0 ? 31u : 1u)) & 31u;
        int dx = kso_sin32(p->h + 8u) * chord / 127;
        int dy = kso_sin32(p->h) * chord / 127;
        kso_line(c, p->x, p->y, p->x + dx, p->y + dy, true);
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rot = (s->now_ms / 150u) & 31u;          /* slow: ~4.8 s/turn */
    int pulse = kso_sin32(s->now_ms / 200u) / 64;       /* -1..1 */
    for (int k = 0; k < 8; k++) {
        pen_t p;
        p.x = 32; p.y = 58;
        p.h = rot + (uint32_t)k * 4u;
        int r = 11 + (k & 1) * 3 + pulse;
        pen_arc(c, &p, r, 8);                          /* circle(5+n, 90) */
        p.h = (p.h + (uint32_t)(6 + (k & 3))) & 31u;    /* left(ang) */
        pen_arc(c, &p, r, 5);                           /* circle(5+n, 60) */
    }
    kso_fill_circle(c, 32, 58, 3, true);
    kso_draw_text_centered(c, 32, 2, "MANDALA", true);
    kso_draw_text_centered(c, 32, 118, "P 08", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rot = (s->now_ms / 150u) & 31u;
    int pulse = kso_sin32(s->now_ms / 200u + 9u) / 64;
    for (int k = 0; k < 8; k++) {
        uint32_t ph = rot + (uint32_t)k * 4u;
        pen_t p;
        p.x = 32 + 7 * kso_sin32(ph + 8u) / 127;      /* petals on a ring */
        p.y = 56 + 7 * kso_sin32(ph) / 127;
        p.h = ph;
        int r = 10 + (k & 1) * 2 + pulse;               /* larger radius */
        pen_arc(c, &p, r, 8);
        p.h = (p.h + 10u) & 31u;
        pen_arc(c, &p, r, 6);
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
