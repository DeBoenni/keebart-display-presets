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
 */
#include "oled_canvas.h"

#define RR_RINGS  4
#define RR_PERIOD 2200u        /* one ring per 2.2 s, the four staggered */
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
   breaks up into a dotted trace. */
static void circle_plot(kso_canvas_t *c, int cx, int cy, int r, int dash) {
    int x = r, y = 0, err = 1 - r;
    int step = 0;
    while (x >= y) {
        if (dash <= 1 || ((step / dash) & 1) == 0) {
            kso_px(c, cx + x, cy + y, true);
            kso_px(c, cx - x, cy + y, true);
            kso_px(c, cx + x, cy - y, true);
            kso_px(c, cx - x, cy - y, true);
            kso_px(c, cx + y, cy + x, true);
            kso_px(c, cx - y, cy + x, true);
            kso_px(c, cx + y, cy - x, true);
            kso_px(c, cx - y, cy - x, true);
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
        int r = RR_MINR + (int)(age * (uint32_t)(RR_MAXR - RR_MINR) / RR_PERIOD);
        int dash = 1 + (int)(age * 3u / RR_PERIOD);     /* old rings break up */
        circle_plot(c, cx, cy, r, dash);
    }
    if (((t / 250u) & 1u) == 0u) kso_fill_circle(c, cx, cy, 1, true);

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
            uint32_t rem = RR_LIFE - (s->now_ms - rr_push[idx]);
            int ir = 1 + (int)(rem * 4u / RR_LIFE);       /* icon radius 1..5 */
            circle_plot(c, 14, y + 8, ir, 1);
            kso_rect(c, 24, y + 5, 34, 7, true);          /* life trough */
            int wbar = (int)(rem * 32u / RR_LIFE);
            if (wbar > 0) kso_fill_rect(c, 25, y + 6, wbar, 5, true);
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
