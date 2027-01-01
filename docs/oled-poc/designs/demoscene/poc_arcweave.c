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
 *
 * Motion: ease-out family on beat-driven moves; the slow heading drift and
 * ring rotation stay linear on purpose (continuous ambient loops per spec).
 * Hero: the growing weave tip (left) / the breathing arc pairs (right).
 * Support: step counter, frame border. Texture: Bayer-dithered ring
 * twinkle. Timing: weave steps quantized to 200 ms; each new step's arcs
 * fade in over 100 ms via 4x4 Bayer dither; a ghost of the previous tip
 * follows through for 100 ms after each step lands; 100 ms anticipation
 * pull-back before the weave restarts. Ring pulse stagger: 100 ms per
 * ring, capped at 500 ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

typedef struct { int x, y; uint32_t h; } pen_t;

/* Plot helper: level 16 = solid, lower = 4x4 Bayer-dithered density. */
static void plot_l(kso_canvas_t *c, int x, int y, int level) {
    if (level >= 16) kso_px(c, x, y, true);
    else kmo_dither_px(c, x, y, level);
}

/* Dithered line: Bresenham plotting through the 4x4 Bayer matrix. */
static void line_d(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plot_l(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* One arc: sweep in 32-step units (signed); chord per step ~ r/5.
 * level 16 = solid; lower = Bayer-dithered (fade-in / ghost). */
static void pen_arc(kso_canvas_t *c, pen_t *p, int r, int sweep, int level) {
    int n = sweep < 0 ? -sweep : sweep;
    int chord = r / 5;
    if (chord < 1) chord = 1;
    for (int i = 0; i < n; i++) {
        p->h = (p->h + (sweep < 0 ? 31u : 1u)) & 31u;
        int dx = kso_sin32(p->h + 8u) * chord / 127;
        int dy = kso_sin32(p->h) * chord / 127;
        if (level >= 16) kso_line(c, p->x, p->y, p->x + dx, p->y + dy, true);
        else line_d(c, p->x, p->y, p->x + dx, p->y + dy, level);
        p->x += dx;
        p->y += dy;
    }
}

/* Midpoint circle outline (the SDK only ships a filled circle).
 * level 16 = solid; lower = Bayer-dithered twinkle. */
static void circle_o(kso_canvas_t *c, int cx, int cy, int r, int level) {
    if (r <= 0) { plot_l(c, cx, cy, level); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        plot_l(c, cx + x, cy + y, level); plot_l(c, cx + y, cy + x, level);
        plot_l(c, cx - y, cy + x, level); plot_l(c, cx - x, cy + y, level);
        plot_l(c, cx - x, cy - y, level); plot_l(c, cx - y, cy - x, level);
        plot_l(c, cx + y, cy - x, level); plot_l(c, cx + x, cy - y, level);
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
static void weave_step(kso_canvas_t *c, pen_t *p, int i, int level) {
    int r = 4 + i;                        /* radius grows every step */
    pen_arc(c, p, r, -3, level);          /* circle(i, -30)  -> right 30 deg */
    p->h = (p->h + 14u) & 31u;            /* left(-200) */
    pen_arc(c, p, r, 6, level);           /* circle(-i, -60) -> left 60 deg */
    p->h = (p->h + 18u) & 31u;            /* right(-200) */
    pen_arc(c, p, 3, -8, level);          /* circle(1, -90) */
    pen_arc(c, p, 12, -8, level);         /* circle(10, -90) */
    /* deterministic wander control: hash the step + heading, flip sometimes */
    uint32_t hsh = (uint32_t)i * 2654435761u ^ (p->h * 40503u);
    if ((hsh >> 29) & 1u) p->h = (p->h + 16u) & 31u;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % 200u;                 /* 200 ms per step */
    uint32_t k = (s->now_ms / 200u + 12u) % 23u;       /* 0..22, then restart */
    pen_t p;
    p.x = 32; p.y = 64; p.h = (s->now_ms / 1000u) & 31u;
    int gx = p.x, gy = p.y;      /* tip position before the newest step */
    int pdx = 0, pdy = 0;        /* net direction of the newest step */
    for (uint32_t i = 1u; i <= k; i++) {
        if (i == k) { gx = p.x; gy = p.y; }
        int px = p.x, py = p.y;
        /* Newest step fades in over its first 100 ms (Bayer dither). */
        int level = 16;
        if (i == k && phase < 100u) level = 2 + (int)(phase * 14u / 100u);
        weave_step(c, &p, (int)i, level);
        if (i == k) { pdx = p.x - px; pdy = p.y - py; }
    }
    /* Follow-through: ghost of the previous tip settles for 100 ms. */
    if (phase < 100u && k > 0u) {
        int gl = 12 - (int)(phase * 8u / 100u);
        kmo_dither_px(c, gx, gy, gl);
        kmo_dither_px(c, gx + 1, gy, gl);
    }
    /* Hero tip; anticipation: 100 ms pull-back before the weave restarts. */
    int tx = p.x, ty = p.y;
    if (k == 22u && phase >= 100u) {
        if (pdx > 0) tx--; else if (pdx < 0) tx++;
        if (pdy > 0) ty--; else if (pdy < 0) ty++;
    }
    kso_fill_circle(c, tx, ty, 1, true);
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    kso_draw_text_centered(c, 32, 2, "WEAVE", true);
    char b[4];
    fmt3(b, k);
    kso_draw_text(c, 8, 118, "K", true);
    kso_draw_text(c, 20, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t base = (s->now_ms / 200u) & 31u;           /* quantized rotation */
    uint32_t k = (s->now_ms / 200u + 12u) % 23u;
    for (int j = 1; j <= 9; j++) {                 /* 9 concentric pairs */
        /* Eased breathing pulse (2 s cycle), staggered 100 ms per ring,
         * capped at 500 ms total (j % 5). */
        uint32_t cyc = (s->now_ms + (uint32_t)(j % 5) * 100u) % 2000u;
        int pulse = cyc < 1000u ? kmo_ease_in_out(cyc, 1000u)
                                : kmo_ease_in_out(2000u - cyc, 1000u);
        int r = j * 3 + pulse * 2 / 1000;
        for (int half = 0; half < 2; half++) {      /* two opposite arcs */
            uint32_t a0 = base + (uint32_t)j * 3u + (uint32_t)half * 16u;
            pen_t p;
            p.x = 32 + r * kso_sin32(a0 + 8u) / 127;
            p.y = 60 + r * kso_sin32(a0) / 127;
            p.h = (a0 + 8u) & 31u;                 /* tangent to the ring */
            pen_arc(c, &p, r, 7, 16);
        }
    }
    /* Texture: outer ring twinkles via a slow Bayer density breathe. */
    uint32_t tcyc = s->now_ms % 4000u;
    int tlevel = tcyc < 2000u
        ? 10 + kmo_ease_in_out(tcyc, 2000u) * 6 / 1000
        : 16 - kmo_ease_in_out(tcyc - 2000u, 2000u) * 6 / 1000;
    circle_o(c, 32, 60, 29, tlevel);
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
