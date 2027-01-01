// Animation: always
/*
 * PoC 42 — "Endless Runner" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. The runner, the obstacle track and the
 * jump arc are read from the same clock, and the jump period equals the time
 * one obstacle slot needs to travel a slot spacing, so each arc peaks as an
 * obstacle passes under the runner.
 *
 * Left:  ground track over sleeper ties, running character with alternating
 *        legs, obstacles scrolling in from the right, and the dotted jump arc.
 * Right: distance counter, speed bars from wpm, jump-height gauge plus a strip
 *        that counts down to the next slot crossing.
 *
 * Motion: the jump keeps its parabolic arc (quantized to a 400 ms window,
 *   1100 ms slot period). Anticipation: 1 px crouch in the 100 ms before
 *   take-off. Follow-through: Bayer-dithered landing dust decays with
 *   ease_out over 100 ms, and the dotted arc trail fades with age. Hero =
 *   runner, support = obstacles, texture = stars/skyline/ties. All rates
 *   quantized to 100 ms (4 px/100 ms scroll).
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (dust decay, settles). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define GROUND_Y  104
#define SKY_Y     72                  /* distant horizon line                  */
#define SCROLL_PX_PER_100MS 4u        /* world scroll, quantized to 100 ms     */
#define TRACK_PX  132u                /* repeating track: three slots          */
#define GAP_PX    44u                 /* distance between two slots            */
#define AIR_MS    400u                /* airborne time in ms (quantized)       */
#define PERIOD_MS (GAP_PX * 100u / SCROLL_PX_PER_100MS)  /* 1100 ms per slot   */
#define SPAN_MS   (AIR_MS / 2u)       /* half the flight, arc peak offset      */
#define TRACK_PH  99u                 /* phase that parks a slot at the runner */
#define PEAK_PX   20                  /* arc peak in pixels                    */

/* Flight arc as a downward parabola over the airborne window. The window is
   shifted by half its length, so the peak lands on the slot crossing. */
static int jump_height(uint32_t now_ms) {
    uint32_t t = (now_ms + SPAN_MS) % PERIOD_MS;
    if (t >= AIR_MS) return 0;
    return (int)(t * (AIR_MS - t) / 2000u);   /* peak 20 px at t=200 */
}

/* Fixed-width decimal digits, most significant first. */
static void draw_digits(kso_canvas_t *c, int x, int y, uint32_t v, int digits) {
    for (int i = digits - 1; i >= 0; i--) {
        kso_draw_char(c, x + i * 6, y, (char)('0' + (int)(v % 10u)), true);
        v /= 10u;
    }
}

/* Runner at column x with feet on `feet`; the legs alternate every step. */
static void draw_runner(kso_canvas_t *c, int x, int feet, uint32_t step) {
    int swing = ((step & 1u) != 0u) ? 3 : -1;
    kso_fill_circle(c, x + 3, feet - 11, 2, true);                 /* head  */
    kso_vline(c, x + 3, feet - 9, 6, true);                        /* torso */
    kso_line(c, x + 3, feet - 7, x + 5 - swing, feet - 4, true);   /* arm   */
    kso_line(c, x + 3, feet - 4, x + 3 + swing, feet, true);       /* leg   */
    kso_line(c, x + 3, feet - 4, x - swing, feet, true);           /* leg   */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t scroll = (s->now_ms / 100u) * SCROLL_PX_PER_100MS;

    /* crescent moon: a disc with a shifted disc cut out of it */
    kso_fill_circle(c, 45, 17, 5, true);
    kso_fill_circle(c, 48, 14, 4, false);

    /* stars, one hidden in three so the sky twinkles */
    static const uint8_t STAR[6][2] = { {8, 8}, {22, 16}, {34, 6}, {14, 28}, {56, 34}, {28, 40} };
    for (int i = 0; i < 6; i++) {
        if (((s->now_ms / 400u) + (uint32_t)i) % 3u != 0u)
            kso_px(c, STAR[i][0], STAR[i][1], true);
    }

    kso_hline(c, 0, SKY_Y, 64, true);

    /* distant skyline: hollow blocks drifting at a quarter of world speed */
    static const uint8_t SKY_W[4] = { 12, 8, 14, 10 };
    static const uint8_t SKY_H[4] = { 14, 21, 10, 17 };
    for (int i = 0; i < 4; i++) {
        int w = (int)SKY_W[i];
        int top = SKY_Y - (int)SKY_H[i];
        int bx = 68 - (int)(((uint32_t)i * 26u + scroll / 4u) % 104u);
        kso_rect(c, bx, top, w, (int)SKY_H[i], true);
        kso_px(c, bx + 3, top + 4, true);              /* lit window */
        kso_px(c, bx + 7, top + 9, true);
    }

    /* obstacles ride a modulo track: three slots, no list to grow or free */
    static const uint8_t OBST_H[3] = { 8, 12, 10 };
    for (int i = 0; i < 3; i++) {
        int x = 112 - (int)((scroll + (uint32_t)i * GAP_PX + TRACK_PH) % TRACK_PX);
        int h = (int)OBST_H[i];
        kso_rect(c, x, GROUND_Y - h, 6, h, true);
        kso_hline(c, x + 1, GROUND_Y - h + 2, 4, true);
    }

    /* dotted arc: the last four flight positions behind the runner,
       fading with age (Bayer follow-through) */
    for (int k = 1; k <= 4; k++) {
        int ay = GROUND_Y - jump_height(s->now_ms - (uint32_t)k * 100u);
        if (ay < GROUND_Y) dither_px(c, 13 - k * 3, ay + 2, 16 - k * 3);
    }

    /* anticipation: 1 px crouch in the 100 ms before take-off;
       follow-through: Bayer-dithered dust for 100 ms after landing */
    uint32_t cyc = s->now_ms % PERIOD_MS;
    uint32_t takeoff = PERIOD_MS - SPAN_MS;
    int crouch = (cyc + 100u >= takeoff && cyc < takeoff) ? 1 : 0;
    draw_runner(c, 13, GROUND_Y - jump_height(s->now_ms) + crouch, s->now_ms / 100u);
    if (cyc >= SPAN_MS && cyc < SPAN_MS + 100u) {
        int lvl = 16 - ease_out((int)((cyc - SPAN_MS) * 256u / 100u)) * 16 / 256;
        dither_px(c, 11, GROUND_Y - 1, lvl);
        dither_px(c, 15, GROUND_Y - 1, lvl);
        dither_px(c, 18, GROUND_Y - 2, lvl / 2);
    }

    kso_hline(c, 0, GROUND_Y, 64, true);
    /* sleeper ties on the track below the horizon, moving with the world */
    for (int i = 0; i < 6; i++) {
        int tx = 62 - (int)(((uint32_t)i * 13u + scroll) % 78u);
        kso_fill_rect(c, tx, GROUND_Y + 6, 3, 16, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t scroll = (s->now_ms / 100u) * SCROLL_PX_PER_100MS;
    int jh = jump_height(s->now_ms);

    kso_draw_text_centered(c, 32, 4, "RUNNER", true);
    kso_hline(c, 2, 14, 60, true);

    kso_draw_text(c, 3, 18, "DIST", true);
    draw_digits(c, 3, 28, (scroll / 2u) % 10000u, 4);
    kso_draw_text(c, 27, 28, "M", true);

    kso_draw_text(c, 3, 40, "SPEED", true);
    draw_digits(c, 44, 40, s->wpm, 3);
    int seg = (int)s->wpm / 16;
    if (seg > 8) seg = 8;
    for (int i = 0; i < 8; i++) {
        int bx = 2 + i * 7;
        if (i < seg) kso_fill_rect(c, bx, 50, 6, 8, true);
        else kso_rect(c, bx, 50, 6, 8, true);
    }

    /* jump gauge mirrors the same arc height the left half uses */
    kso_draw_text(c, 3, 66, "JUMP", true);
    kso_rect(c, 2, 78, 12, 36, true);
    int fill = jh * 34 / PEAK_PX;
    if (fill > 0) kso_fill_rect(c, 3, 111 - fill, 10, fill, true);
    draw_digits(c, 20, 78, (uint32_t)jh, 2);
    kso_draw_text(c, 34, 78, "PX", true);
    kso_draw_text(c, 20, 92, "MAX", true);
    draw_digits(c, 44, 92, PEAK_PX, 2);
    kso_draw_text(c, 20, 106, "HOP", true);
    draw_digits(c, 44, 106, (s->now_ms / PERIOD_MS) % 1000u, 3);

    /* strip under the gauge: time left until the next slot crosses */
    int left = (int)((PERIOD_MS - (s->now_ms + SPAN_MS) % PERIOD_MS) * 54u / PERIOD_MS);
    kso_rect(c, 2, 118, 58, 5, true);
    if (left > 1) kso_fill_rect(c, 3, 119, left, 3, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
