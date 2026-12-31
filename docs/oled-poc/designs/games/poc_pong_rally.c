// Animation: always
/*
 * PoC 307 — "Rally Pong" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: one ball rides two independent triangle waves, 4..59 px across and
 * 8..118 px down, so a frame is a pure function of now_ms. The x wave sweeps the
 * net at x = 32 once every half period, so the rally counter is now_ms / 2200,
 * taken analytically instead of by watching for hits. Both paddles read the same
 * path at a fixed delay, so a lagging paddle is just an earlier sample of the ball.
 *
 * Left:  walls, dashed centre net, left paddle at a fixed 150 ms lag, ball + trail.
 * Right: bordered court, right paddle whose lag shrinks with wpm, rally counter,
 *        wpm digits with a bar, lag gauge, net pips.
 */
#include "oled_canvas.h"

#define BALL_PERIOD_X 40u
#define BALL_PERIOD_Y 27u
#define BALL_SPAN_X 55
#define BALL_SPAN_Y 110
#define PADDLE_H 12
#define LEFT_LAG 150u
#define TRAIL_MS 70u
#define CROSS_MS 2200u

/* Ping-pong 0..span, one pixel per `period` ms. */
static int tri(uint32_t t, uint32_t period, int span) {
    uint32_t phase = (t / period) % (uint32_t)(span * 2);
    if (phase > (uint32_t)span) phase = (uint32_t)span * 2u - phase;
    return (int)phase;
}

static int ball_x(uint32_t t) { return 4 + tri(t, BALL_PERIOD_X, BALL_SPAN_X); }
static int ball_y(uint32_t t) { return 8 + tri(t, BALL_PERIOD_Y, BALL_SPAN_Y); }

/* Clamp a paddle top so the whole paddle stays on the court. */
static int paddle_top(int ball, int lo, int hi) {
    int top = ball - PADDLE_H / 2;
    if (top < lo) top = lo;
    if (top > hi) top = hi;
    return top;
}

/* A 2x scaled font glyph, ten by fourteen pixels. */
static void glyph2x(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned)(unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
        }
    }
}

/* Two digit readout; a single digit keeps the blank seat so the layout holds. */
static void digits2(char *out, unsigned value) {
    if (value > 99u) value = 99u;
    out[0] = value >= 10u ? (char)('0' + value / 10u) : ' ';
    out[1] = (char)('0' + value % 10u);
    out[2] = 0;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    kso_fill_rect(c, 0, 0, (int)KSO_WIDTH, 2, true);          /* top wall */
    kso_fill_rect(c, 0, (int)KSO_HEIGHT - 2, (int)KSO_WIDTH, 2, true);
    for (int y = 6; y < 122; y += 6) kso_vline(c, 32, y, 3, true);   /* dashed net */

    int top = paddle_top(ball_y(t - LEFT_LAG), 4, 120 - PADDLE_H);
    kso_fill_rect(c, 1, top, 3, PADDLE_H, true);
    kso_fill_rect(c, 1, top + PADDLE_H / 2 - 1, 1, 2, false);  /* grip notch */

    for (int k = 4; k >= 1; k--) {                            /* four-dot trail */
        uint32_t then = t - (uint32_t)k * TRAIL_MS;
        int tx = ball_x(then);
        int ty = ball_y(then);
        if (k == 1) kso_fill_rect(c, tx - 1, ty - 1, 2, 2, true);
        else kso_px(c, tx, ty, true);
    }
    kso_fill_rect(c, ball_x(t) - 1, ball_y(t) - 1, 3, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    char num[3];
    kso_round_rect(c, 1, 1, 62, 126, 5, true);                /* court border */

    int lag = 180 - (int)s->wpm;                              /* faster typist, tighter AI */
    if (lag < 20) lag = 20;
    int top = paddle_top(ball_y(t - (uint32_t)lag), 4, 120 - PADDLE_H);
    kso_fill_rect(c, 56, top, 3, PADDLE_H, true);
    kso_fill_rect(c, 58, top + PADDLE_H / 2 - 1, 1, 2, false);

    uint32_t crossings = t / CROSS_MS;
    kso_draw_text_centered(c, 32, 8, "RALLY", true);
    digits2(num, (unsigned)(crossings % 100u));
    glyph2x(c, 22, 18, num[0]);
    glyph2x(c, 32, 18, num[1]);

    kso_draw_text(c, 6, 44, "WPM", true);
    digits2(num, (unsigned)s->wpm);
    glyph2x(c, 6, 52, num[0]);
    glyph2x(c, 16, 52, num[1]);
    kso_rect(c, 34, 50, 20, 16, true);                        /* wpm bar */
    int fill = (int)s->wpm * 12 / 130;
    if (fill > 12) fill = 12;
    kso_fill_rect(c, 36, 63 - fill, 16, fill, true);

    kso_draw_text(c, 6, 76, "LAG", true);
    kso_rect(c, 6, 84, 46, 7, true);                          /* lag gauge */
    int gauge = lag * 44 / 180;
    if (gauge > 44) gauge = 44;
    kso_fill_rect(c, 7, 85, gauge, 5, true);

    kso_draw_text(c, 6, 100, "NET", true);
    int lit = (int)(crossings % 12u);
    for (int i = 0; i < 12; i++) kso_fill_rect(c, 8 + i * 4, 110, 3, 3, i < lit);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
