// Animation: balanced
/*
 * PoC 51 — "Bongo Cat" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the scene is static while idle except a slow head bob
 * (a 19 s sine from now_ms/600), and every keypress throws a 140 ms pulse
 * that slams one paw onto the desk with a burst flash. The slammed paw
 * alternates with the parity of (left_presses + right_presses), so fast
 * typing reads as drumming. Every frame is a pure function of the state.
 *
 * Left:  cat facing right; a MEOW! speech bubble while caps-word is armed.
 * Right: mirrored cat facing left; TEMPO (wpm) and HITS (total presses).
 */
#include "oled_canvas.h"

#define BC_DESK_Y    100        /* desk surface line */
#define BC_PULSE_MS  140u       /* press pulse window */
#define BC_PAW_W     9
#define BC_PAW_H     6

/* Press pulse: live for BC_PULSE_MS after the last keypress. */
static bool bc_pulse(const kso_state_t *s) {
    return s->last_press_ms != 0u && (s->now_ms - s->last_press_ms) < BC_PULSE_MS;
}

/* Half-width of the oval row dy (rx wide, ry tall) via the sine table. */
static int bc_half(int rx, int dy, int ry) {
    int target = dy * 127 / ry;
    int best = 0, best_err = 1000;
    for (int t = 0; t < 32; t++) {
        int e = kso_sin32((uint32_t)t) - target;
        if (e < 0) e = -e;
        if (e < best_err) { best_err = e; best = t; }
    }
    return rx * kso_sin32((uint32_t)(best + 8)) / 127;
}

/* Filled oval (scanlines), the cat's body. */
static void bc_oval(kso_canvas_t *c, int cx, int cy, int rx, int ry) {
    for (int dy = -ry; dy <= ry; dy++) {
        int half = bc_half(rx, dy, ry);
        if (half > 0) kso_hline(c, cx - half, cy + dy, half * 2, true);
    }
}

/* Filled triangle, tip (tx,ty) and horizontal base (bx1..bx2, by). */
static void bc_tri(kso_canvas_t *c, int tx, int ty, int bx1, int bx2, int by) {
    if (ty == by) {
        int xl = bx1 < bx2 ? bx1 : bx2;
        int w = (bx1 < bx2 ? bx2 - bx1 : bx1 - bx2) + 1;
        kso_hline(c, xl, ty, w, true);
        return;
    }
    int n = by > ty ? by - ty : ty - by;
    int step = by > ty ? 1 : -1;
    for (int i = 0; i <= n; i++) {
        int xl = tx + (bx1 - tx) * i / n;
        int xr = tx + (bx2 - tx) * i / n;
        if (xr < xl) { int tmp = xl; xl = xr; xr = tmp; }
        kso_hline(c, xl, ty + step * i, xr - xl + 1, true);
    }
}

/* One paw: rounded rect holding a thick drumstick to a round tip. */
static void bc_paw(kso_canvas_t *c, int px, int py, int sdir, bool down) {
    kso_fill_round_rect(c, px - BC_PAW_W / 2, py, BC_PAW_W, BC_PAW_H, 2, true);
    int tx = down ? px + sdir * 7 : px + sdir * 6;
    int ty = down ? BC_DESK_Y - 1 : py - 5;
    kso_line(c, px, py + 2, tx, ty, true);
    kso_line(c, px + 1, py + 2, tx + 1, ty, true);
    kso_fill_circle(c, tx, ty, 2, true);
}

/* Impact flash: solid dome arc plus three sparks above the stick tip. */
static void bc_burst(kso_canvas_t *c, int cx, int cy) {
    int lx = 0, ly = 0;
    for (int t = 16; t <= 32; t += 2) {
        int ax = cx + kso_sin32((uint32_t)(t + 8)) * 4 / 127;
        int ay = cy + kso_sin32((uint32_t)t) * 4 / 127;
        if (t > 16) kso_line(c, lx, ly, ax, ay, true);
        lx = ax; ly = ay;
    }
    for (int i = 0; i < 3; i++) {
        int t = 19 + i * 3;
        int cph = kso_sin32((uint32_t)(t + 8));
        int sph = kso_sin32((uint32_t)t);
        kso_line(c, cx + cph * 6 / 127, cy + sph * 6 / 127,
                    cx + cph * 9 / 127, cy + sph * 9 / 127, true);
    }
}

/* Side-view bongo cat at cx facing dir (+1 right, -1 left), on the desk. */
static void bc_cat(kso_canvas_t *c, const kso_state_t *s, int cx, int dir) {
    kso_hline(c, 0, BC_DESK_Y, (int)KSO_WIDTH, true);       /* desk surface */

    bool pulse = bc_pulse(s);
    bool even = ((s->left_presses + s->right_presses) & 1u) == 0u;
    bool left_down = pulse && even;      /* even hit -> screen-left paw */
    bool right_down = pulse && !even;

    bc_oval(c, cx + dir * 3, 72, 13, 20);                   /* oval body */

    int bob = kso_sin32(s->now_ms / 600u) * 4 / 127;        /* gentle head bob */
    int hx = cx + dir * 14, hy = 54 + bob;
    bc_tri(c, hx - dir * 8, hy - 20, hx - dir * 13, hx - dir * 3, hy - 7);
    bc_tri(c, hx + dir * 5, hy - 19, hx + dir * 0, hx + dir * 10, hy - 6);
    kso_fill_circle(c, hx, hy, 12, true);                   /* circle head */
    kso_fill_rect(c, hx + dir * 2 - 1, hy - 3, 2, 2, false);/* dot eyes */
    kso_fill_rect(c, hx + dir * 7 - 1, hy - 3, 2, 2, false);
    for (int i = 0; i < 5; i++)                             /* small w mouth */
        kso_px(c, hx + dir * (1 + i), hy + 4 + (i & 1), false);

    bc_paw(c, cx - 14, left_down ? BC_DESK_Y - 4 : 86, -1, left_down);
    bc_paw(c, cx + 14, right_down ? BC_DESK_Y - 4 : 86, 1, right_down);
    if (left_down) bc_burst(c, cx - 21, BC_DESK_Y - 4);
    if (right_down) bc_burst(c, cx + 21, BC_DESK_Y - 4);
}

static void bc_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bc_cat(c, s, 30, 1);
    if (s->locks & KSO_LOCK_CAPS_WORD) {                    /* MEOW! bubble */
        kso_fill_round_rect(c, 20, 4, 37, 13, 4, true);
        kso_draw_text_centered(c, 38, 7, "MEOW!", false);
        bc_tri(c, 44, 31, 34, 41, 17);                      /* bubble tail */
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bc_cat(c, s, 34, -1);
    kso_draw_text(c, 2, 106, "TEMPO", true);
    bc_u32(c, 36, 106, s->wpm);
    kso_draw_text(c, 2, 115, "HITS", true);
    bc_u32(c, 36, 115, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
