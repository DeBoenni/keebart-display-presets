// Animation: always
/*
 * PoC 62 — "Arc Weave" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated weave, inspired by legacy/arc_weave.py in
 * AaricaMatrix/TurtleAnimations: each step draws circle(i,-30), turns,
 * circle(-i,-60), turns back, then two small 90-degree arcs — the radius
 * grows every step and the turn direction alternates, so the arcs
 * interlock. A tiny integer turtle does the walking; a hash of the step
 * index flips the heading about half the time to keep the walk on screen.
 * The step count cycles from now_ms, so frames are deterministic.
 *
 * Left:  the free weave growing step by step inside a frame, with a counter.
 * Right: concentric arc pairs (opposite arcs of growing radius) + step count.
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

static void fmt3(char *buf, unsigned v) {
    buf[0] = (char)('0' + (v / 100u) % 10u);
    buf[1] = (char)('0' + (v / 10u) % 10u);
    buf[2] = (char)('0' + v % 10u);
    buf[3] = '\0';
}

/* One weave step: growing radius, alternating direction, like arc_weave.py. */
static void weave_step(kso_canvas_t *c, pen_t *p, int i) {
    int r = 4 + i;                        /* radius grows every step */
    pen_arc(c, p, r, -3);                 /* circle(i, -30)  -> right 30 deg */
    p->h = (p->h + 14u) & 31u;            /* left(-200) */
    pen_arc(c, p, r, 6);                  /* circle(-i, -60) -> left 60 deg */
    p->h = (p->h + 18u) & 31u;            /* right(-200) */
    pen_arc(c, p, 3, -8);                 /* circle(1, -90) */
    pen_arc(c, p, 12, -8);                /* circle(10, -90) */
    /* deterministic wander control: hash the step + heading, flip sometimes */
    uint32_t hsh = (uint32_t)i * 2654435761u ^ (p->h * 40503u);
    if ((hsh >> 29) & 1u) p->h = (p->h + 16u) & 31u;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t k = (s->now_ms / 110u + 12u) % 23u;   /* 0..22 steps, then restart */
    pen_t p;
    p.x = 32; p.y = 64; p.h = (s->now_ms / 900u) & 31u;
    for (uint32_t i = 1u; i <= k; i++) weave_step(c, &p, (int)i);
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    kso_draw_text_centered(c, 32, 2, "WEAVE", true);
    char b[4];
    fmt3(b, k);
    kso_draw_text(c, 8, 118, "K", true);
    kso_draw_text(c, 20, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t base = (s->now_ms / 150u) & 31u;
    uint32_t k = (s->now_ms / 110u + 12u) % 23u;
    for (int j = 1; j <= 9; j++) {                 /* 9 concentric pairs */
        int r = j * 3;
        for (int half = 0; half < 2; half++) {      /* two opposite arcs */
            uint32_t a0 = base + (uint32_t)j * 3u + (uint32_t)half * 16u;
            pen_t p;
            p.x = 32 + r * kso_sin32(a0 + 8u) / 127;
            p.y = 60 + r * kso_sin32(a0) / 127;
            p.h = (a0 + 8u) & 31u;                 /* tangent to the ring */
            pen_arc(c, &p, r, 7);
        }
    }
    circle_o(c, 32, 60, 29, true);
    kso_draw_text_centered(c, 32, 2, "ARCS", true);
    char b[4];
    fmt3(b, k);
    kso_draw_text(c, 4, 118, "STEP", true);
    kso_draw_text(c, 34, 118, b, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
