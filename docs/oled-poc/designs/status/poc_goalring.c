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
 *
 * Motion: ease-out family for every transition; linear only inside the
 *         continuous comet orbit and hatch slide (loops, per spec).
 *         Hero:    the ring fill — each press retracts the fill one slot for
 *                  100 ms (anticipation), then eases to the new filled count
 *                  over 300 ms; the boundary bead Bayer-fades in at the
 *                  fractional edge and the leading knob rides the fill.
 *         Support: the percent readout holds the previous value until 100 ms
 *                  after the fill lands (follow-through); the right-hand
 *                  progress bar derives from the same eased fill; the comet
 *                  tail fades through Bayer density steps.
 *         Texture: the comet orbit and the sliding hatch (slow loops).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define GOAL 4000u                  /* presses per day that close the ring */
#define SEG 64                      /* arc slots per turn */
#define CX 32
#define CY 50
#define R_OUT 26
#define R_IN 20

#define RING_ANTIC_MS  100u
#define RING_FILL_MS   300u
#define RING_PCT_MS    500u    /* follow-through: 100 ms after fill lands */

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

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

/* Filled bead gated through the Bayer dither (boundary bead fade-in). */
static void bead_fade(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r * r && fade_hit(cx + dx, cy + dy, level)) {
                kso_px(c, cx + dx, cy + dy, true);
            }
        }
    }
}

/* Bresenham line gated through the Bayer dither (comet tail fade). */
static void line_fade(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (fade_hit(x0, y0, level)) kso_px(c, x0, y0, true);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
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

/* Ring fill track in 1/256-slot fixed point: 100 ms anticipation retract,
 * then a 300 ms ease-out to the new filled count. */
static struct {
    int from256;
    int target256;
    int shown256;
    uint32_t ms;
    uint8_t primed;
} ring_fill;

static int fill_eased(const kso_state_t *s, int target256) {
    if (ring_fill.primed == 0u || ring_fill.target256 != target256) {
        ring_fill.from256 = ring_fill.primed ? ring_fill.shown256 : target256;
        ring_fill.target256 = target256;
        ring_fill.ms = s->now_ms;
        ring_fill.primed = 1u;
    }
    uint32_t age = s->now_ms - ring_fill.ms;
    int dir = (ring_fill.target256 > ring_fill.from256) ? 1
            : (ring_fill.target256 < ring_fill.from256 ? -1 : 0);
    int start = ring_fill.from256 - dir * 256;  /* anticipation retract */
    int shown;
    if (age < RING_ANTIC_MS) {
        shown = start;
    } else {
        uint32_t t = age - RING_ANTIC_MS;
        if (t > RING_FILL_MS) t = RING_FILL_MS;
        int p = ease_out((int)(t * 256u / RING_FILL_MS));
        shown = start + (ring_fill.target256 - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    ring_fill.shown256 = shown;
    return shown;
}

/* Percent readout clock: holds the previous value until the fill lands. */
static struct {
    uint32_t cur;
    uint32_t prev;
    uint32_t ms;
    uint8_t primed;
} pct_trk;

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    uint32_t pct = percent_of(presses);
    int filled = (int)((pct * SEG + 99u) / 100u);   /* any progress shows a slot */
    if (filled > SEG) filled = SEG;
    int shown256 = fill_eased(s, filled * 256);

    /* Follow-through: the readout switches 100 ms after the fill lands. */
    if (pct_trk.primed == 0u || pct_trk.cur != pct) {
        pct_trk.prev = pct_trk.primed ? pct_trk.cur : pct;
        pct_trk.cur = pct;
        pct_trk.ms = s->now_ms;
        pct_trk.primed = 1u;
    }
    uint32_t shown_pct = (s->now_ms - pct_trk.ms) >= RING_PCT_MS
                       ? pct_trk.cur : pct_trk.prev;

    kso_draw_text_centered(c, 32, 2, "DAILY GOAL", true);
    kso_hline(c, 2, 11, 60, true);

    int head = (int)((s->now_ms / 100u) & 63u);
    for (int k = 0; k < SEG; k++) {
        int x, y, xi, yi;
        if (k < shown256 / 256) {
            /* overlapping beads on the band radius, so the arc reads solid */
            ring_point(k, (R_IN + R_OUT) / 2, &x, &y);
            kso_fill_circle(c, x, y, (R_OUT - R_IN) / 2, true);
            continue;
        }
        if (k == shown256 / 256 && (shown256 & 255) > 0) {
            /* boundary bead Bayer-fades in at the fractional fill edge */
            ring_point(k, (R_IN + R_OUT) / 2, &x, &y);
            bead_fade(c, x, y, (R_OUT - R_IN) / 2, ((shown256 & 255) * 16) / 256);
            continue;
        }
        ring_point(k, R_OUT, &x, &y);
        ring_point(k, R_OUT - 1, &xi, &yi);
        kso_line(c, xi, yi, x, y, true);            /* free track: dotted rim */
        int back = (head - k) & 63;
        if (back < 5) {
            /* comet tail: the head reaches deepest, the tail fades out
             * through Bayer density steps instead of hard segments */
            ring_point(k, R_OUT - 2 - (4 - back), &xi, &yi);
            line_fade(c, xi, yi, x, y, 16 - back * 3);
        }
    }
    if (shown256 / 256 > 0) {
        int x, y;
        ring_point(shown256 / 256 - 1, R_OUT, &x, &y);
        kso_fill_circle(c, x, y, 2, true);          /* leading knob */
    }

    char num[12];
    int n = fmt_u32(num, shown_pct);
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
    /* The bar derives from the same eased fill as the ring (support). */
    int shown256 = ring_fill.primed ? ring_fill.shown256 : 0;
    int done = (shown256 * 56) / (SEG * 256);
    if (pct != 0u && done == 0) done = 1;           /* keep a sliver visible */
    if (done > 56) done = 56;
    kso_fill_rect(c, 3, 89, done, 6, true);
    for (int i = done; i < 56; i++) {
        /* hatch slides one cell per 100 ms across the part still to fill */
        if (((uint32_t)i + s->now_ms / 100u) % 4u < 2u) kso_vline(c, 3 + i, 89, 6, true);
    }

    kso_hline(c, 2, 104, 60, true);
    kso_draw_text_centered(c, 32, 108, "4000 A DAY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
