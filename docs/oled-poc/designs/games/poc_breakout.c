// Animation: always
/*
 * PoC 79 — "Breakout" (OLED 64x128, Sofle Choc Pro).
 *
 * Self-playing breakout, closed-form in s->now_ms. The ball follows
 * integer triangle waves in x and y; every time it reaches the brick
 * ceiling (top bounce k) it destroys the brick in the column it is
 * crossing, one row per 8 bounces, so the 8x4 brick grid clears
 * row by row. The paddle AI simply tracks the ball's x. Bottom
 * bounces every 5th one count as a miss and cost a life (cycling
 * 3..0). No statics, no floating point.
 *
 * Left:  playfield — border, live brick grid, tracking paddle, ball + trail.
 * Right: SCORE in big digits, LIVES with pips, BRICKS remaining, AI demo ball.
 *
 * Inspired by legacy/starburst_orbit.py (bouncing orbit-like motion) from
 * the TurtleAnimations reference repo.
 */
#include "oled_canvas.h"

#define BR_COLS 8
#define BR_ROWS 4
#define TOP_PERIOD 2964u   /* ms between ball top bounces (y triangle period) */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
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

/* Up to 3 digits, 5x7 font scaled 3x, centered at cx, leading zeros hidden. */
static void draw_big(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4];
    n[0] = (char)('0' + (v / 100u) % 10u);
    n[1] = (char)('0' + (v / 10u) % 10u);
    n[2] = (char)('0' + v % 10u);
    n[3] = '\0';
    const char *start = n;
    if (n[0] == '0') start++;
    if (start[0] == '0' && start[1] != '\0') start++;
    int w = kso_text_width(start);
    for (const char *p = start; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - start) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static int ball_x(uint32_t t) {
    uint32_t tx = (t / 24u) % 128u;
    return tx < 64u ? (int)tx : (int)(128u - tx);
}

static int ball_y(uint32_t t) {
    uint32_t ty = (t / 13u) % 228u;
    return 6 + (ty < 114u ? (int)ty : (int)(228u - ty));
}

/* Brick column the ball is crossing at top bounce k. */
static int brick_col_at(uint32_t k) {
    return ball_x(k * TOP_PERIOD) / 8;
}

/* Brick (c, r) survives unless some top bounce k in its row band hit column c. */
static int brick_alive(uint32_t now, int c, int r) {
    uint32_t bmax = now / TOP_PERIOD;
    for (int k = r * BR_COLS; k < r * BR_COLS + BR_COLS; k++) {
        if ((uint32_t)k <= bmax && brick_col_at((uint32_t)k) == c) return 0;
    }
    return 1;
}

static uint32_t brick_stats(uint32_t now, uint32_t *destroyed) {
    uint32_t d = 0;
    for (int r = 0; r < BR_ROWS; r++) {
        for (int c = 0; c < BR_COLS; c++) {
            if (!brick_alive(now, c, r)) d++;
        }
    }
    *destroyed = d;
    return d * 10u;
}

/* Bottom bounces at 1482 + m*2964 ms; bounces with m % 5 == residue are
 * misses, where residue is hashed per boot so the pattern varies. */
static int lives_now(uint32_t now) {
    if (now < 1482u) return 3;
    uint32_t residue = hash32(0xCAF7u) % 5u;
    uint32_t mmax = (now - 1482u) / TOP_PERIOD;
    uint32_t misses = mmax >= residue ? (mmax - residue) / 5u + 1u : 0u;
    return (int)(3u - misses % 4u);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);

    for (int r = 0; r < BR_ROWS; r++) {
        for (int cc = 0; cc < BR_COLS; cc++) {
            if (brick_alive(now, cc, r)) {
                kso_fill_rect(c, cc * 8 + 1, 6 + r * 5, 6, 3, true);
            }
        }
    }

    /* paddle AI tracks the ball's x */
    int bx = ball_x(now);
    int px = bx - 6;
    if (px < 0) px = 0;
    if (px > 52) px = 52;
    kso_fill_rect(c, px, 122, 12, 4, true);

    /* ball trail + ball */
    for (int k = 2; k >= 1; k--) {
        uint32_t pt = now - (uint32_t)k * 90u;
        kso_px(c, ball_x(pt), ball_y(pt), true);
    }
    kso_fill_circle(c, bx, ball_y(now), 2, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t destroyed;
    uint32_t score = brick_stats(now, &destroyed);
    int lives = lives_now(now);

    kso_draw_text_centered(c, 32, 4, "BREAKOUT", true);
    kso_draw_text(c, 2, 20, "SCORE", true);
    draw_big(c, 32, 30, score);

    kso_hline(c, 4, 58, 56, true);
    kso_draw_text(c, 2, 66, "LIVES", true);
    draw_u32(c, 44, 66, (uint32_t)lives);
    for (int i = 0; i < 3; i++) {
        if (i < lives) kso_fill_rect(c, 40 + i * 8, 76, 6, 6, true);
        else kso_rect(c, 40 + i * 8, 76, 6, 6, true);
    }

    kso_draw_text(c, 2, 90, "BRICKS", true);
    draw_u32(c, 44, 90, (uint32_t)(BR_COLS * BR_ROWS) - destroyed);

    kso_hline(c, 4, 102, 56, true);
    kso_draw_text(c, 2, 112, "AI", true);
    /* demo ball bouncing (guarantees motion on this half) */
    uint32_t m = (now / 11u) % 40u;
    int my = 106 + (int)(m < 20u ? m : 40u - m);
    kso_fill_circle(c, 56, my, 2, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
