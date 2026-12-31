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
 */
#include "oled_canvas.h"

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t base = (s->now_ms / 110u) & 31u;        /* ~3.5 s per turn */
    int r = 7 + kso_sin32(s->now_ms / 140u) / 42;     /* pulse 4..10 */
    for (int i = 0; i < 16; i++) {
        uint32_t ph = base + (uint32_t)i * 2u;       /* 16 circles, 22.5 deg apart */
        int cx = 32 + 20 * kso_sin32(ph + 8u) / 127;
        int cy = 60 + 20 * kso_sin32(ph) / 127;
        circle_o(c, cx, cy, r, true);
    }
    kso_fill_circle(c, 32, 60, 3, true);
    kso_draw_text_centered(c, 32, 2, "LOTUS", true);
    char b[4];
    fmt3(b, base * 45u / 4u);                         /* phase steps -> degrees */
    kso_draw_text(c, 8, 118, "ROT", true);
    kso_draw_text(c, 32, 118, b, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t base = (s->now_ms / 170u) & 31u;        /* slower turn */
    int cr = 15 + kso_sin32(s->now_ms / 140u + 7u) / 48;  /* 13..17 */
    for (int i = 0; i < 12; i++) {
        uint32_t ph = base + (uint32_t)((i * 8) / 3); /* 12 circles around the ring */
        int cx = 32 + 15 * kso_sin32(ph + 8u) / 127;
        int cy = 62 + 15 * kso_sin32(ph) / 127;
        circle_o(c, cx, cy, cr, true);                /* outline passes near center */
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
