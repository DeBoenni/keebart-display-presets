// Animation: balanced
/*
 * PoC 942 — "Skeleton Archer"
 *
 * Left: a blocky skeleton (skull, ribs, legs) holds a bow that draws back on
 *       every keypress and releases with a wobble, plus a slow idle volley.
 * Right: the arrow flies across the panel with a fading trail and bursts into
 *        a hit spark on the target; the score strip shows right_presses.
 *
 * Motion: the bow draw eases out into a full-draw hold (anticipation); the
 *        string snaps back ease-out with a decaying wobble (follow-through);
 *        the arrow flies a half-sine arc (rises then falls, constant
 *        horizontal speed) and the hit spark bursts ease-out. The arrow
 *        trail fades by Bayer density with distance and the hit spark rays
 *        dissolve through the 4x4 Bayer matrix (kmo_dither_px /
 *        kmo_fade_out_level) over their final 200 ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define SK_CYCLE 6000u
#define SK_DRAW_MS 400u
#define SK_FLY_MS 1000u
#define SK_SPARK_MS 1500u

static uint32_t sk_hash(uint32_t i) {
    return (i * 2654435761u + 31u) >> 24;
}

/* Shot phase: a keypress wins, otherwise a slow idle volley cycle. */
static uint32_t sk_shot_age(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age < SK_SPARK_MS) return age;
    uint32_t c = s->now_ms % SK_CYCLE;
    return c < SK_SPARK_MS ? c : SK_SPARK_MS;
}

/* Bow draw in pixels: wind up, loose with the arrow, idle wobble otherwise. */
static int sk_draw_amt(uint32_t p, const kso_state_t *s) {
    if (p < SK_DRAW_MS) {
        /* wind-up: fast pull that settles at full draw (anticipation hold) */
        return kmo_ease_out(p, SK_DRAW_MS) * 10 / 1000;
    }
    if (p < SK_FLY_MS) {
        /* loose: string snaps back ease-out with a decaying wobble */
        uint32_t r = p - SK_DRAW_MS;
        int back = kmo_ease_out(r, SK_FLY_MS - SK_DRAW_MS);
        int wob = kso_sin32(r / 20u) * (int)(SK_FLY_MS - p) / 600 / 24;
        return 10 - back * 10 / 1000 + wob;
    }
    return 1 + (kso_sin32(s->now_ms / 220u) + 127) / 200;
}

static void sk_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void sk_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t p = sk_shot_age(s);
    int draw = sk_draw_amt(p, s);

    kso_hline(c, 0, 112, 64, true);

    int bob = kso_sin32(s->now_ms / 260u) / 60;
    int x = 12;
    int top = 50 + bob;

    /* skull with dark eyes and a jaw line */
    kso_rect(c, x, top, 12, 10, true);
    kso_fill_rect(c, x + 3, top + 4, 2, 2, false);
    kso_fill_rect(c, x + 7, top + 4, 2, 2, false);
    kso_hline(c, x, top + 8, 12, true);
    /* ribcage */
    kso_rect(c, x + 2, top + 12, 8, 18, true);
    kso_hline(c, x + 2, top + 17, 8, true);
    kso_hline(c, x + 2, top + 22, 8, true);
    kso_hline(c, x + 2, top + 27, 8, true);
    /* legs */
    kso_vline(c, x + 3, top + 30, 32, true);
    kso_vline(c, x + 8, top + 30, 32, true);

    /* arm out to the bow */
    int by0 = top + 2;
    kso_line(c, x + 10, top + 14, 34, top + 16, true);

    /* bow limb: curved stave */
    for (int t = 0; t <= 36; t++) {
        int bend = kso_sin32((uint32_t)(t * 32 / 36));
        kso_px(c, 44 - bend * 3 / 127, by0 + t, true);
    }
    /* string pulled back by the draw amount */
    int sx = 44 - draw;
    kso_line(c, 44, by0, sx, by0 + 18, true);
    kso_line(c, sx, by0 + 18, 44, by0 + 36, true);
    if (p < SK_FLY_MS) {
        kso_hline(c, sx - 8, by0 + 18, 9, true); /* nocked arrow */
    }
}

static void sk_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t p = sk_shot_age(s);

    /* target at the right edge */
    kso_rect(c, 52, 64, 11, 11, true);
    kso_fill_rect(c, 57, 69, 2, 2, true);

    if (p >= SK_DRAW_MS && p < SK_FLY_MS) {
        /* arrow in flight with a fading trail */
        uint32_t t = p - SK_DRAW_MS;
        int ax = 6 + (int)(t * 48u / (SK_FLY_MS - SK_DRAW_MS));
        /* half-sine arc: rises then falls back to the target line */
        int ay = 70 - kso_sin32(t * 16u / (SK_FLY_MS - SK_DRAW_MS)) * 8 / 127;
        for (int k = 1; k <= 4; k++) {
            int tx = ax - k * 4;
            /* trail fades by Bayer density with distance behind the arrow
               (was a binary dash pattern) */
            if (tx >= 0) kmo_dither_px(c, tx, ay + k, 16 - k * 3);
        }
        kso_hline(c, ax - 6, ay, 7, true);
        kso_px(c, ax + 1, ay, true);
        kso_px(c, ax - 6, ay - 1, true);
    } else if (p >= SK_FLY_MS && p < SK_SPARK_MS) {
        /* hit spark where the arrow lands; rays dissolve through the Bayer
           matrix over their final 200 ms */
        uint32_t u = p - SK_FLY_MS;
        /* ease-out burst: rays snap out fast, then settle */
        int len = kmo_ease_out(u, SK_SPARK_MS - SK_FLY_MS) * 8 / 1000;
        if (len > 8) len = 8;
        int lvl = u > 300u ? kmo_fade_out_level(u - 300u, 200u) : 16;
        for (int i = 0; i < 8; i++) {
            uint32_t h = sk_hash((uint32_t)i * 7u + 11u);
            int dx = kso_sin32(h & 31u) * len / 127;
            int dy = kso_sin32((h & 31u) + 8u) * len / 127;
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int steps = adx > ady ? adx : ady;
            if (steps < 1) steps = 1;
            for (int j = 0; j <= steps; j++) {
                kmo_dither_px(c, 55 + dx * j / steps, 70 + dy * j / steps, lvl);
            }
        }
        kmo_dither_hline(c, 48, 70, 8, lvl); /* stuck arrow */
    }

    /* score strip: hits count the right-hand presses */
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 121, "HITS", true);
    sk_draw_u32(c, 28, 121, s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) sk_render_left(c, s);
    else sk_render_right(c, s);
}
