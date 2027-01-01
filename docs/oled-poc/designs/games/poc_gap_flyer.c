// Animation: always
/*
 * PoC 309 — "Gap Flyer" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. The bird bobs on one 32-step sine. A pipe
 * column still to the right of the bird needs a fixed travel time to reach it,
 * so the gap of that column is the bird's own sine sampled at the arrival time
 * instead of a hash. Every shaft therefore opens exactly where the bird will
 * be, and the fly-through is real rather than staged. The whole frame is
 * closed form in s->now_ms: no statics, no heap, no floating point.
 *
 * Left:  playfield with hollow pipe shafts and lips scrolling in from the
 *        right, a two-frame wing bar on the bobbing bird, a ground line with
 *        speed dashes.
 * Right: gap scorer, a beat-pulsing flap bar, one bob period plotted with a
 *        bar riding the live phase, amplitude and period digits, WPM.
 *
 * Motion: hero = bird on its sine bob (gap columns still open exactly where
 *   the bird will be); support = wing bar and flap bar, which now ease
 *   between frames with ease_in_out on a 200 ms beat (100 ms transition +
 *   100 ms hold) instead of snapping; texture = ground dashes + a Bayer-
 *   dithered afterglow trailing the live phase bar. Scroll and bob rates
 *   quantized to 100 ms (4 px/100 ms, 200 ms per sine step).
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; symmetric ease (moves, wing beats). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256 + 8));   /* cos: 127 -> -127 */
    return 128 - (c * 128) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define BIRD_X    15
#define BIRD_CY   58
#define BOB_AMP   32
#define BOB_DIV   200u   /* ms per sine step, so one bob period is 6400 ms */
#define BOB_PERIOD (32u * BOB_DIV)
#define SPACING   26     /* px between pipe columns */
#define PIPE_W    8      /* px across one shaft, walls included */
#define GAP_HALF  11     /* half height of the opening the bird flies through */
#define SCROLL_PX_PER_100MS 4u   /* right-to-left scroll, quantized */
#define GROUND_Y  118

static int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Bird centre: one sine, kept clear of the top edge and of the ground. */
static int bird_y(uint32_t t) {
    return clamp_i(BIRD_CY + kso_sin32(t / BOB_DIV) * BOB_AMP / 127, 22, GROUND_Y - 12);
}

/* Gap centre of a pipe column, read at the moment the column reaches the
   bird. A column still ahead arrives after (x - BIRD_X) * SCROLL_MS, one
   already behind arrived that long ago, so the opening of every column sits
   where the bird itself will be when it gets there. */
static int gap_for(uint32_t t, int x) {
    int dx = x - BIRD_X;
    uint32_t arrive = dx >= 0 ? t + (uint32_t)dx * 100u / SCROLL_PX_PER_100MS
                              : t - (uint32_t)(-dx) * 100u / SCROLL_PX_PER_100MS;
    return bird_y(arrive);
}

/* 5x7 text scaled by `scale`, centred on cx. */
static void draw_scaled_text(kso_canvas_t *c, int cx, int y, const char *text, int scale, bool on) {
    int n = 0;
    while (text[n] != '\0' && n < 6) n++;
    if (n == 0) return;
    int x0 = cx - (n * 6 - 1) * scale / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)text[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, on);
                }
            }
        }
    }
}

/* Up to four digits of v, scaled and centred. */
static void draw_num(kso_canvas_t *c, int cx, int y, int v, int scale) {
    char rev[4];
    char text[5];
    int n = 0;
    if (v < 0) v = 0;
    if (v > 9999) v = 9999;
    if (v == 0) rev[n++] = '0';
    while (v > 0 && n < 4) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (int i = 0; i < n; i++) text[i] = rev[n - 1 - i];
    text[n] = '\0';
    draw_scaled_text(c, cx, y, text, scale, true);
}

/* Body, beak and a wing bar that eases between frames on a 200 ms beat
   (100 ms ease_in_out transition + 100 ms hold) instead of snapping. */
static void draw_bird(kso_canvas_t *c, uint32_t t, int by) {
    kso_fill_circle(c, BIRD_X, by, 4, true);
    uint32_t beat = t / 200u;
    uint32_t bph = t % 200u;
    int target = (beat & 1u) ? 3 : -4;      /* down : up */
    int prev = (beat & 1u) ? -4 : 3;
    int blend = bph < 100u ? ease_in_out((int)(bph * 256u / 100u)) : 256;
    int off = prev + (target - prev) * blend / 256;
    kso_fill_rect(c, BIRD_X - 7, by + off, 6, 2, true);
    kso_px(c, BIRD_X + 5, by, true);
    kso_px(c, BIRD_X + 5, by + 1, true);
    kso_px(c, BIRD_X + 2, by - 2, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int scroll = (int)((t / 100u) * SCROLL_PX_PER_100MS);

    /* ground line, then two dash rows running at the scroll rate */
    kso_hline(c, 0, GROUND_Y, (int)KSO_WIDTH, true);
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        if (((x + scroll) % 7) < 3) kso_px(c, x, GROUND_Y + 3, true);
        if (((x + scroll / 2) % 9) < 2) kso_px(c, x, GROUND_Y + 6, true);
    }

    int base = scroll / SPACING;
    for (int k = base - 1; k <= base + 2; k++) {
        int sx = k * SPACING - scroll;
        if (sx + PIPE_W + 2 < 0 || sx - 2 > (int)KSO_WIDTH) continue;
        int gy = gap_for(t, sx + PIPE_W / 2);
        int top = gy - GAP_HALF;
        int bot = gy + GAP_HALF;
        /* lips: a 3 px bar that overhangs the shaft on both sides */
        kso_fill_rect(c, sx - 2, top - 3, PIPE_W + 4, 3, true);
        kso_fill_rect(c, sx - 2, bot + 1, PIPE_W + 4, 3, true);
        /* hollow shaft: two walls, open between the lips */
        if (top > 3) {
            kso_vline(c, sx, 0, top - 3, true);
            kso_vline(c, sx + PIPE_W - 1, 0, top - 3, true);
        }
        if (bot + 4 < GROUND_Y) {
            kso_vline(c, sx, bot + 4, GROUND_Y - 4 - bot, true);
            kso_vline(c, sx + PIPE_W - 1, bot + 4, GROUND_Y - 4 - bot, true);
        }
    }

    draw_bird(c, t, bird_y(t));
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int gaps = (int)((t / 100u) * SCROLL_PX_PER_100MS) / SPACING;
    uint32_t phase = (t / BOB_DIV) & 31u;
    uint32_t beat = t / 200u;                 /* same 200 ms beat as the wing */
    uint32_t bph = t % 200u;
    int blend = bph < 100u ? ease_in_out((int)(bph * 256u / 100u)) : 256;

    kso_draw_text_centered(c, 32, 2, "GAPS", true);
    draw_num(c, 32, 11, gaps, 3);

    /* flap bar: eased fill driven by the same 200 ms beat as the wing */
    kso_round_rect(c, 4, 36, 56, 10, 3, true);
    int fw = 52 * blend / 256;
    if ((beat & 1u) == 0u) fw = 52 - fw;
    if (fw > 0) kso_fill_rect(c, 6, 38, fw, 6, true);
    kso_draw_text(c, 2, 50, "FLAP", true);
    if (blend > 128) kso_fill_rect(c, 48, 50, 12, 7, true);
    else kso_rect(c, 48, 50, 12, 7, true);

    /* one bob period: the trace is the bird's table, the bar sits at the live
       phase of that same table */
    kso_draw_text(c, 2, 62, "BOB", true);
    for (int x = 0; x < 58; x += 4) kso_px(c, 3 + x, 82, true);
    for (int x = 0; x < 60; x++) {
        int py = 82 - kso_sin32((uint32_t)x * 32u / 60u) * 11 / 127;
        kso_px(c, 2 + x, py, true);
    }
    int cur = 2 + (int)(phase * 60u / 32u);
    int hole = 82 - kso_sin32((uint32_t)(cur - 2) * 32u / 60u) * 11 / 127;
    for (int y = 70; y <= 94; y++) {
        if (y < hole - 1 || y > hole + 1) kso_px(c, cur, y, true);
    }
    /* dithered afterglow trailing the live phase bar (texture layer) */
    for (int d = 1; d <= 6; d++) {
        int px2 = cur - d * 2;
        if (px2 < 2) break;
        int hy = 82 - kso_sin32((uint32_t)(px2 - 2) * 32u / 60u) * 11 / 127;
        dither_px(c, px2, hy, 16 - d * 2);
    }

    kso_draw_text(c, 2, 100, "AMP", true);
    draw_num(c, 40, 100, BOB_AMP, 1);
    kso_draw_text(c, 2, 110, "PER", true);
    draw_num(c, 50, 110, (int)BOB_PERIOD, 1);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_num(c, 50, 120, (int)s->wpm, 1);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
