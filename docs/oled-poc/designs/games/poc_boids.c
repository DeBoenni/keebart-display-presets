// Animation: always
/*
 * PoC 45 — "Boid Flock" (OLED 64x128, Sofle Choc Pro).
 *
 * Six boids on closed-form orbits: each boid's centre, radius and phase
 * are hashed from its index, the whole flock drifts with now_ms, and
 * coordinates wrap at the screen edges (2^32 is a multiple of 64/128, so
 * the unsigned-cast trick gives a correct positive modulo). Every boid is
 * drawn as a 3x3 block with a heading tick from its velocity direction
 * and a 3-dot trail from earlier now_ms samples. The right half shows a
 * cohesion meter computed from the live spread of the flock plus WPM.
 * No statics, no floating point.
 *
 * Left:  flock with trails and heading ticks inside a border.
 * Right: COHESION in big digits, cohesion bar, WPM, mini radar sweep.
 *
 * Inspired by physics/interactions.py (attraction between agents) and
 * physics/galaxy.py (N-body orbital particles) from the TurtleAnimations
 * reference repo.
 */
#include "oled_canvas.h"

#define N_BOIDS 6

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Up to 3 digits, 5x7 font scaled 3x, centered at cx, leading zeros hidden. */
static void draw_big(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4];
    n[0] = (char)('0' + (v / 100u) % 10u);
    n[1] = (char)('0' + (v / 10u) % 10u);
    n[2] = (char)('0' + v % 10u);
    n[3] = '\0';
    const char *start = n;
    if (n[0] == '0') start++;
    if (start[0] == '0' && start[1] != '\0') start++;
    int w = kso_text_width(start);
    for (const char *p = start; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - start) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static uint32_t boid_h(int i) {
    return hash32(0xB01Du + (uint32_t)i * 0x9E3779B1u);
}

static void boid_pos(uint32_t h, int i, uint32_t t, int *x, int *y) {
    int cx = (int)(h % 64u);
    int cy = (int)((h >> 7u) % 128u);
    int rad = 16 + (int)((h >> 14u) % 18u);
    uint32_t div = 24u + (uint32_t)i * 7u;
    uint32_t ph = t / div + (h >> 20u);
    int ox = kso_sin32(ph) * rad / 127;
    int oy = kso_sin32(ph + 8u) * rad / 127;
    *x = (int)((uint32_t)(cx + (int)(t / 40u) + ox) % 64u);
    *y = (int)((uint32_t)(cy + (int)(t / 55u) + oy) % 128u);
}

/* Approximate velocity over a 60 ms horizon, for the heading tick. */
static void boid_vel(uint32_t h, int i, uint32_t t, int *dx, int *dy) {
    int rad = 16 + (int)((h >> 14u) % 18u);
    uint32_t div = 24u + (uint32_t)i * 7u;
    uint32_t ph = t / div + (h >> 20u);
    uint32_t ph2 = (t + 60u) / div + (h >> 20u);
    *dx = 1 + (kso_sin32(ph2) - kso_sin32(ph)) * rad / 127;
    *dy = 1 + (kso_sin32(ph2 + 8u) - kso_sin32(ph + 8u)) * rad / 127;
}

/* 0..100: 100 when the flock is bunched at its centroid, lower when spread. */
static int cohesion(uint32_t now) {
    int xs[N_BOIDS], ys[N_BOIDS];
    int sx = 0, sy = 0;
    for (int i = 0; i < N_BOIDS; i++) {
        boid_pos(boid_h(i), i, now, &xs[i], &ys[i]);
        sx += xs[i];
        sy += ys[i];
    }
    int mx = sx / N_BOIDS, my = sy / N_BOIDS;
    int dev = 0;
    for (int i = 0; i < N_BOIDS; i++) {
        int ax = xs[i] - mx; if (ax < 0) ax = -ax;
        int ay = ys[i] - my; if (ay < 0) ay = -ay;
        dev += ax + ay;
    }
    dev /= N_BOIDS;
    int coh = 100 - dev * 2;
    if (coh < 0) coh = 0;
    return coh;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    for (int i = 0; i < N_BOIDS; i++) {
        uint32_t h = boid_h(i);
        for (int k = 3; k >= 1; k--) {
            int tx, ty;
            boid_pos(h, i, now - (uint32_t)k * 110u, &tx, &ty);
            kso_px(c, tx, ty, true);
        }
        int x, y, dx, dy;
        boid_pos(h, i, now, &x, &y);
        boid_vel(h, i, now, &dx, &dy);
        kso_fill_rect(c, x - 1, y - 1, 3, 3, true);
        kso_line(c, x, y, x + dx * 2, y + dy * 2, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int coh = cohesion(now);

    kso_draw_text_centered(c, 32, 4, "COHESION", true);
    draw_big(c, 32, 16, (uint32_t)coh);

    kso_hline(c, 4, 46, 56, true);
    kso_rect(c, 4, 54, 56, 9, true);
    int fw = 54 * coh / 100;
    if (fw > 0) kso_fill_rect(c, 5, 55, fw, 7, true);

    kso_draw_text(c, 2, 70, "WPM", true);
    draw_u32(c, 34, 70, s->wpm);
    kso_draw_text(c, 2, 82, "6 BOIDS", true);

    kso_hline(c, 4, 92, 56, true);
    /* mini radar: ring, rotating sweep, one blip per boid */
    kso_fill_circle(c, 32, 112, 14, true);
    kso_fill_circle(c, 32, 112, 13, false);
    kso_px(c, 32, 112, true);
    uint32_t a = now / 25u;
    kso_line(c, 32, 112, 32 + kso_sin32(a) * 12 / 127, 112 + kso_sin32(a + 8u) * 12 / 127, true);
    for (int i = 0; i < N_BOIDS; i++) {
        int x, y;
        boid_pos(boid_h(i), i, now, &x, &y);
        kso_px(c, 32 + (x - 32) * 3 / 8, 112 + (y - 64) / 10, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
