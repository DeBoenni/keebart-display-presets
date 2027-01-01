// Animation: balanced
/*
 * PoC 92 — "Spirit Level" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the bubble settles from the clamped left/right press
 * imbalance and keeps a gentle wobble driven by now_ms. Inspired by
 * TurtleAnimations physics/forces.py (force balance) and physics/engine.py
 * (fixed-step integration).
 *
 * Left:  level body, vial with center/end ticks, the bubble, L/R counts.
 * Right: tilt in degrees, balance percent with a bar, and a mini vial whose
 *        bubble wobbles with now_ms.
 *
 * Motion: easing family = ease-out for the bubble (400 ms into each new
 *         balance point). HERO = vial bubble; SUPPORT = balance bar
 *         (Bayer-dithered leading edge); TEXTURE = ambient wobble (slow sine
 *         loop). Anticipation: the bubble counter-moves 1 px away from the
 *         new target during the first 100 ms of each move. Follow-through: a
 *         settle wobble decays over 500 ms after the bubble lands. All
 *         durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the bubble into each new balance point; the balance bar
 * edge fades via 4x4 Bayer ordered dithering. All durations are multiples
 * of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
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

/* Press imbalance: sign in {-1,0,+1}, frac = |L-R|*100/(L+R) in 0..100. */
static void imbalance(const kso_state_t *s, int *sign, int *frac) {
    uint32_t l = s->left_presses;
    uint32_t r = s->right_presses;
    if (l > 1000000u) l = 1000000u;
    if (r > 1000000u) r = 1000000u;
    uint32_t total = l + r;
    if (total == 0u) { *sign = 0; *frac = 0; return; }
    uint32_t d;
    int sg;
    if (l >= r) { d = l - r; sg = 1; } else { d = r - l; sg = -1; }
    if (d > total) d = total;
    *sign = sg;
    *frac = (int)(d * 100u / total);
}

/* Gentle bubble wobble, -5..+5 px. */
static int wobble(const kso_state_t *s) {
    return (kso_sin32(s->now_ms / 40u) * 5) / 127;
}

/* Bubble motion state, one slot per panel side (left vial / right mini). */
typedef struct {
    int x;
    int from;
    int target;
    uint32_t start;
    bool primed;
} bubble_state_t;

static bubble_state_t g_bubble[2];

/* Bubble motion: 400 ms ease-out into the new balance point, a 100 ms
 * anticipation counter-move at the start of each move, and a decaying
 * settle wobble for 500 ms after landing (follow-through). The ambient
 * wobble() rides on top as the texture layer. */
static int bubble_pos(const kso_state_t *s, int slot, int target, int lo, int hi) {
    bubble_state_t *b = &g_bubble[slot];
    if (!b->primed) {
        b->primed = true;
        b->x = target;
        b->from = target;
        b->target = target;
        b->start = s->now_ms;
    }
    if (target != b->target) {
        b->from = b->x;
        b->target = target;
        b->start = s->now_ms;
    }
    uint32_t el = s->now_ms - b->start;
    if (el >= 400u) b->x = b->target;
    else b->x = b->from + (b->target - b->from) *
                ease_out((int)(el * 256u / 400u)) / 256;
    int display = b->x;
    if (el < 100u && b->target != b->from) {
        /* anticipation: counter-move 1 px away from the new target */
        display += b->target > b->from ? -1 : 1;
    }
    if (el >= 400u && el < 900u) {
        /* follow-through: settle wobble decays over 500 ms after landing */
        int amp = (int)((900u - el) / 100u);
        display += (kso_sin32(s->now_ms / 40u) * amp) / 127;
    }
    return clampi(display + wobble(s), lo, hi);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int sign, frac;
    imbalance(s, &sign, &frac);
    int bx = bubble_pos(s, 0, 32 + sign * frac * 20 / 100, 12, 52);

    kso_rect(c, 2, 34, 60, 58, true);
    kso_draw_text_centered(c, 32, 38, "LEVEL", true);

    /* vial */
    kso_round_rect(c, 6, 54, 52, 16, 8, true);
    /* ticks: center pair + ends */
    kso_vline(c, 30, 50, 8, true);
    kso_vline(c, 33, 50, 8, true);
    kso_vline(c, 8, 58, 12, true);
    kso_vline(c, 55, 58, 12, true);

    /* bubble as a ring */
    kso_fill_round_rect(c, bx - 6, 56, 13, 12, 6, true);
    kso_fill_round_rect(c, bx - 4, 58, 9, 8, 4, false);

    kso_draw_text(c, 6, 78, "L", true);
    draw_u32(c, 14, 78, s->left_presses);
    kso_draw_text(c, 36, 78, "R", true);
    draw_u32(c, 44, 78, s->right_presses);

    kso_draw_text_centered(c, 32, 100, "-20 0 +20", true);
    kso_hline(c, 6, 112, 52, true);
    kso_draw_text_centered(c, 32, 118, "SPIRIT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int sign, frac;
    imbalance(s, &sign, &frac);
    int deg = sign * frac * 45 / 100;          /* -45..+45 */

    uint32_t l = s->left_presses;
    uint32_t r = s->right_presses;
    if (l > 1000000u) l = 1000000u;
    if (r > 1000000u) r = 1000000u;
    uint32_t total = l + r;
    uint32_t bal = 0u;
    if (total != 0u) {
        uint32_t mn = l < r ? l : r;
        bal = mn * 200u / total;               /* 0..100 */
    }

    kso_draw_text_centered(c, 32, 2, "TILT", true);

    int ad = deg < 0 ? -deg : deg;
    char buf[8];
    int n = 0;
    buf[n++] = sign < 0 ? '-' : (sign > 0 ? '+' : ' ');
    buf[n++] = (char)('0' + (ad / 10) % 10);
    buf[n++] = (char)('0' + ad % 10);
    buf[n++] = ' ';
    buf[n++] = 'D';
    buf[n++] = 'E';
    buf[n++] = 'G';
    buf[n] = '\0';
    kso_draw_text_centered(c, 32, 18, buf, true);

    kso_draw_text(c, 2, 38, "BAL", true);
    draw_u32(c, 26, 38, bal);
    kso_draw_text(c, 48, 38, "%", true);

    /* balance bar: solid core plus a Bayer-dithered leading edge */
    kso_rect(c, 2, 54, 60, 10, true);
    int bl = (int)(bal * 58u / 100u);
    if (bl > 0) {
        int solid = bl > 2 ? bl - 2 : bl;
        kso_fill_rect(c, 3, 55, solid, 8, true);
        for (int j = 0; j < 8; j++) {
            for (int i = solid; i < bl && i < 58; i++) {
                if (dither_on(3 + i, 55 + j, 16 - (i - solid) * 8)) {
                    kso_px(c, 3 + i, 55 + j, true);
                }
            }
        }
    }

    /* mini vial, bubble wobbles with now_ms */
    kso_round_rect(c, 8, 80, 48, 14, 7, true);
    kso_vline(c, 31, 78, 10, true);
    kso_vline(c, 32, 78, 10, true);
    int bx = bubble_pos(s, 1, 32 + sign * frac * 16 / 100, 14, 50);
    kso_fill_round_rect(c, bx - 4, 82, 9, 10, 5, true);
    kso_fill_round_rect(c, bx - 2, 84, 5, 6, 3, false);

    kso_draw_text_centered(c, 32, 106, "BALANCE", true);

    /* wobble meter */
    int w = wobble(s);
    kso_draw_text(c, 2, 118, "WOB", true);
    kso_vline(c, 40, 116, 11, true);
    kso_line(c, 40, 122, 40 + w * 4, 122, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
