// Animation: balanced
/*
 * PoC 32 — "Daily Goal Ring" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttles when idle. The ring is built
 * from 64 arc slots sampled off the 32-step sine table, so the ring needs no
 * angle arithmetic; the filled count follows presses against a daily goal. A
 * comet orbits the free part of the track so the gauge reads as live.
 *
 * Left:  goal ring with the percentage inside, press table below.
 * Right: presses still to go at double size, goal/done/WPM rows, progress bar.
 */
#include "oled_canvas.h"

#define GOAL 4000u                  /* presses per day that close the ring */
#define SEG 64                      /* arc slots per turn */
#define CX 32
#define CY 50
#define R_OUT 26
#define R_IN 20

/* Sine for one of 64 slots, squared up from the 32 table steps. */
static int sin64(uint32_t slot) {
    int a = kso_sin32(slot >> 1);
    int b = kso_sin32((slot >> 1) + 1u);
    return a + ((b - a) * (int)(slot & 1u)) / 2;
}

/* Point on the ring at slot k, counting clockwise from twelve o'clock. */
static void ring_point(int k, int r, int *out_x, int *out_y) {
    uint32_t a = (80u - (uint32_t)k) & 63u;   /* slot 0 sits at the top */
    int si = sin64(a);
    int co = sin64((a + 16u) & 63u);          /* cos(a) is sin(a + quarter) */
    *out_x = CX + co * r / 127;
    *out_y = CY - si * r / 127;
}

/* Decimal text for v without leading zeros, NUL terminated. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = 0;
    return n;
}

/* Label on the left, number flush right, one line. */
static void row_value(kso_canvas_t *c, int y, const char *label, uint32_t v) {
    char num[12];
    fmt_u32(num, v);
    kso_draw_text(c, 3, y, label, true);
    kso_draw_text(c, 61 - kso_text_width(num), y, num, true);
}

/* One 5x7 glyph at double size: ten pixels wide, fourteen tall. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++)
        for (int row = 0; row < 7; row++)
            if (cols[col] & (uint8_t)(1u << row))
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
}

/* Goal progress in whole percent; a zero goal collapses to zero percent. */
static uint32_t percent_of(uint32_t presses) {
    uint32_t goal = GOAL;
    if (goal == 0u) return 0u;
    uint32_t pct = (presses * 100u) / goal;
    return pct > 100u ? 100u : pct;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    uint32_t pct = percent_of(presses);
    int filled = (int)((pct * SEG + 99u) / 100u);   /* any progress shows a slot */
    if (filled > SEG) filled = SEG;

    kso_draw_text_centered(c, 32, 2, "DAILY GOAL", true);
    kso_hline(c, 2, 11, 60, true);

    int head = (int)((s->now_ms / 70u) & 63u);
    for (int k = 0; k < SEG; k++) {
        int x, y, xi, yi;
        if (k < filled) {
            /* overlapping beads on the band radius, so the arc reads solid */
            ring_point(k, (R_IN + R_OUT) / 2, &x, &y);
            kso_fill_circle(c, x, y, (R_OUT - R_IN) / 2, true);
            continue;
        }
        ring_point(k, R_OUT, &x, &y);
        ring_point(k, R_OUT - 1, &xi, &yi);
        kso_line(c, xi, yi, x, y, true);            /* free track: dotted rim */
        int back = (head - k) & 63;
        if (back < 5) {
            /* comet tail: the head reaches deepest, the tail fades out */
            ring_point(k, R_OUT - 2 - (4 - back), &xi, &yi);
            kso_line(c, xi, yi, x, y, true);
        }
    }
    if (filled > 0) {
        int x, y;
        ring_point(filled - 1, R_OUT, &x, &y);
        kso_fill_circle(c, x, y, 2, true);          /* leading knob */
    }

    char num[12];
    int n = fmt_u32(num, pct);
    int x0 = 32 - (n * 12 - 2) / 2;
    for (int i = 0; i < n; i++) big_glyph(c, x0 + i * 12, 40, num[i]);
    kso_draw_text_centered(c, 32, 58, "%", true);

    kso_hline(c, 2, 84, 60, true);
    row_value(c, 88, "TODAY", presses);
    row_value(c, 100, "GOAL", GOAL);
    row_value(c, 112, "LEFT", presses < GOAL ? GOAL - presses : 0u);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    uint32_t pct = percent_of(presses);
    uint32_t left = presses < GOAL ? GOAL - presses : 0u;

    kso_draw_text_centered(c, 32, 2, "REMAINING", true);
    char num[12];
    int n = fmt_u32(num, left);
    int x0 = 32 - (n * 12 - 2) / 2;
    for (int i = 0; i < n; i++) big_glyph(c, x0 + i * 12, 12, num[i]);
    kso_hline(c, 2, 30, 60, true);

    row_value(c, 34, "GOAL", GOAL);
    row_value(c, 46, "DONE", presses);
    row_value(c, 58, "WPM", s->wpm);
    kso_hline(c, 2, 70, 60, true);

    kso_draw_text_centered(c, 32, 76, "PROGRESS", true);
    kso_rect(c, 2, 88, 60, 8, true);
    int done = (int)(pct * 56u / 100u);
    if (pct != 0u && done == 0) done = 1;           /* keep a sliver visible */
    kso_fill_rect(c, 3, 89, done, 6, true);
    for (int i = done; i < 56; i++) {
        /* hatch slides one cell per 40 ms across the part still to fill */
        if (((uint32_t)i + s->now_ms / 40u) % 4u < 2u) kso_vline(c, 3 + i, 89, 6, true);
    }

    kso_hline(c, 2, 104, 60, true);
    kso_draw_text_centered(c, 32, 108, "4000 A DAY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
