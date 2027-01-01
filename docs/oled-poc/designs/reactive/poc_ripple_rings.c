// Animation: always
/*
 * PoC 317 — "Ripple Rings" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the left well keeps rippling from now_ms alone, while the right
 * half remembers the last four presses so each one gets its own decaying row.
 * A press is noticed by last_press_ms moving, every age is an unsigned
 * difference, and a row drops out once its life has run out.
 *
 * Left:  up to four rings expanding from the centre, each plotted point by
 *        point on its circumference, over a crossed well with horizon ticks
 *        along the side edges.
 * Right: a four-row press stack, each row with a shrinking icon and a
 *        remaining-life bar, above "PRESSED nnn" and "STACK n/4".
 *
 * Motion: HERO = the newest ring (left) / newest press row (right). SUPPORT =
 *   the older rings and rows. TEXTURE = horizon ticks, crossed well, and the
 *   breathing centre mouth.
 *   Easing: ring expansion runs ease-out (fast burst, decelerating drift)
 *   instead of linear growth; row icons shrink on an ease-out curve so they
 *   settle gently at minimum size.
 *   Stagger: the four rings are offset by 500 ms each (RR_PERIOD/4, at the
 *   500 ms cap) and each press row fades in over its first 100 ms.
 *   Anticipation + follow-through: a new row's icon overshoots +1 px for its
 *   first 100 ms (the pop) before settling to its eased size.
 *   Bayer dithering: aging rings fade by density (16 -> 4) on top of their
 *   dash breakup, row icons fade in by density, and the centre mouth breathes
 *   through a Bayer gate instead of a binary 250 ms blink.
 *   All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* ---------- motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------- */

/* t in [0,256] -> [0,256]. Quarter-sine decelerate, linearly interpolated
 * between kso_sin32 table entries for full 256-step resolution. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 32u;
    uint32_t frac = (uint32_t)t % 32u;
    int a = kso_sin32(ph);
    int b = kso_sin32(ph + 1u);
    int s = a + ((b - a) * (int)frac) / 32;
    return (s * 256) / 127;
}

/* 4x4 Bayer ordered dither: simulates opacity levels 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
     15,  7, 13,  5
};

static bool dither_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return (int)BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < level;
}

#define RR_RINGS  4
#define RR_PERIOD 2000u        /* one ring per 2 s; the four stagger 500 ms */
#define RR_MINR   3
#define RR_MAXR   28
#define RR_STACK  4
#define RR_LIFE   6000u        /* a press row lives this long */

static uint32_t rr_push[RR_STACK];   /* push stamps, newest last */
static int rr_n;                     /* live rows, 0..RR_STACK */
static uint32_t rr_seen;             /* last observed last_press_ms */
static bool rr_seeded;

/* Circumference as eight mirrored octants (midpoint circle, no square root and
   no angle table), walking the rim once so the pixels stay contiguous. `dash`
   above one drops alternating groups of rim steps, which is how an older ring
   breaks up into a dotted trace. `level` gates every pixel through the Bayer
   matrix so aging rings fade by density. */
static void circle_plot(kso_canvas_t *c, int cx, int cy, int r, int dash, int level) {
    int x = r, y = 0, err = 1 - r;
    int step = 0;
    while (x >= y) {
        if (dash <= 1 || ((step / dash) & 1) == 0) {
            if (dither_on(cx + x, cy + y, level)) kso_px(c, cx + x, cy + y, true);
            if (dither_on(cx - x, cy + y, level)) kso_px(c, cx - x, cy + y, true);
            if (dither_on(cx + x, cy - y, level)) kso_px(c, cx + x, cy - y, true);
            if (dither_on(cx - x, cy - y, level)) kso_px(c, cx - x, cy - y, true);
            if (dither_on(cx + y, cy + x, level)) kso_px(c, cx + y, cy + x, true);
            if (dither_on(cx - y, cy + x, level)) kso_px(c, cx - y, cy + x, true);
            if (dither_on(cx + y, cy - x, level)) kso_px(c, cx + y, cy - x, true);
            if (dither_on(cx - y, cy - x, level)) kso_px(c, cx - y, cy - x, true);
        }
        step++;
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

static void horizon_ticks(kso_canvas_t *c) {
    for (int y = 6; y < 126; y += 7) {
        kso_px(c, 0, y, true);
        kso_px(c, 1, y, true);
        kso_px(c, 62, y, true);
        kso_px(c, 63, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int cx = 32, cy = 60;

    horizon_ticks(c);
    /* crossed well: four arms around a square mouth at the centre */
    kso_hline(c, 10, cy, 18, true);
    kso_hline(c, 36, cy, 18, true);
    kso_vline(c, cx, 40, 16, true);
    kso_vline(c, cx, 64, 16, true);

    for (int k = 0; k < RR_RINGS; k++) {
        uint32_t age = (t + (uint32_t)k * (RR_PERIOD / RR_RINGS)) % RR_PERIOD;
        /* ease-out expansion: fast burst, decelerating drift */
        int eased = ease_out((int)(age * 256u / RR_PERIOD));
        int r = RR_MINR + eased * (RR_MAXR - RR_MINR) / 256;
        int dash = 1 + (int)(age * 3u / RR_PERIOD);     /* old rings break up */
        int level = 16 - (int)(age * 12u / RR_PERIOD);  /* ...and fade 16 -> 4 */
        circle_plot(c, cx, cy, r, dash, level);
    }

    /* The centre mouth breathes on a frame-quantized sine through a Bayer
     * gate (soft pulse) instead of a binary blink. */
    int pulse = 8 + kso_sin32(t / 200u) * 8 / 127;      /* 0..16 */
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dither_on(cx + dx, cy + dy, pulse)) kso_px(c, cx + dx, cy + dy, true);
        }
    }

    kso_draw_text_centered(c, 32, 114, "RIPPLE", true);
}

/* Detect a new press, keep the rows newest last, and drop expired rows. */
static void stack_update(const kso_state_t *s) {
    if (!rr_seeded) {
        rr_seeded = true;
        rr_seen = s->last_press_ms;
        if (s->last_press_ms != 0u) {
            rr_push[0] = s->last_press_ms;
            rr_n = 1;
        }
    }
    if (s->last_press_ms != rr_seen && s->last_press_ms != 0u) {
        rr_seen = s->last_press_ms;
        if (rr_n == RR_STACK) {
            for (int i = 0; i < RR_STACK - 1; i++) rr_push[i] = rr_push[i + 1];
            rr_push[RR_STACK - 1] = s->last_press_ms;
        } else {
            rr_push[rr_n++] = s->last_press_ms;
        }
    }
    int keep = 0;
    for (int i = 0; i < rr_n; i++) {
        if (s->now_ms - rr_push[i] < RR_LIFE) rr_push[keep++] = rr_push[i];
    }
    rr_n = keep;
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[4];
    stack_update(s);

    kso_draw_text_centered(c, 32, 1, "DROPS", true);

    for (int row = 0; row < RR_STACK; row++) {
        int y = 14 + row * 21;
        int idx = rr_n - 1 - row;             /* newest press sits on top */
        if (idx < 0) {                        /* empty slot: hollow, dashed */
            kso_rect(c, 9, y + 3, 11, 11, true);
            for (int x = 24; x < 58; x += 4) kso_px(c, x, y + 8, true);
        } else {
            uint32_t age = s->now_ms - rr_push[idx];
            uint32_t rem = RR_LIFE - age;
            /* Icon shrinks on an ease-out curve (gentle settle at minimum
             * size); a new row overshoots +1 px for its first 100 ms — the
             * anticipation pop — then settles (follow-through). */
            int eased = ease_out((int)(age * 256u / RR_LIFE));
            int ir = 5 - eased * 4 / 256;
            if (age < 100u) ir += 1;
            /* Rows fade in by Bayer density over their first 100 ms. */
            int level = age < 100u ? (int)(age * 16u / 100u) + 1 : 16;
            circle_plot(c, 14, y + 8, ir, 1, level);
            kso_rect(c, 24, y + 5, 34, 7, true);          /* life trough */
            int wbar = (int)(rem * 32u / RR_LIFE);
            if (wbar > 0) kso_fill_rect(c, 25, y + 6, wbar, 5, true);
            /* soft leading edge: the next column is half-dithered */
            if (wbar < 32) {
                for (int j = 0; j < 5; j++) {
                    if (dither_on(25 + wbar, y + 6 + j, 8)) {
                        kso_px(c, 25 + wbar, y + 6 + j, true);
                    }
                }
            }
        }
        for (int x = 4; x < 60; x += 3) kso_px(c, x, y + 19, true);
    }

    /* Age of the newest row in ms, pinned at 999 once it is over a second. */
    uint32_t age = rr_n > 0 ? s->now_ms - rr_push[rr_n - 1] : 0u;
    if (age > 999u) age = 999u;
    kso_draw_text(c, 2, 102, "PRESSED", true);
    buf[0] = (char)('0' + (int)((age / 100u) % 10u));
    buf[1] = (char)('0' + (int)((age / 10u) % 10u));
    buf[2] = (char)('0' + (int)(age % 10u));
    buf[3] = '\0';
    kso_draw_text(c, 45, 102, rr_n > 0 ? buf : "---", true);

    kso_draw_text(c, 2, 112, "STACK", true);
    buf[0] = (char)('0' + rr_n);
    buf[1] = '/';
    buf[2] = '4';
    buf[3] = '\0';
    kso_draw_text(c, 40, 112, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
