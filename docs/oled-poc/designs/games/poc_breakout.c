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
 *
 * Motion: gravity arcs replace triangle waves — the ball accelerates down
 *   (ease_in) and decelerates up (ease_out), 1500 ms per half flight. Hero =
 *   ball, support = paddle (100 ms tracking lag = follow-through, 1 px
 *   anticipation rise before each bottom bounce, impact squash after),
 *   texture = brick grid. Bricks dissolve over 100 ms via 4x4 Bayer dither;
 *   trail dots fade with age. All durations multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (rises, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; accelerate away (falls, exits). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ordered-dither filled rect (Bayer fade for 1-bit "opacity"). */
static void dither_fill(kso_canvas_t *c, int x, int y, int w, int h, int level) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            dither_px(c, x + i, y + j, level);
}

#define BR_COLS 8
#define BR_ROWS 4
#define TOP_PERIOD 3000u   /* ms between ball top bounces (quantized) */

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
    uint32_t tx = ((t / 100u) * 4u) % 128u;   /* 4 px per 100 ms, quantized */
    return tx < 64u ? (int)tx : (int)(128u - tx);
}

/* Gravity arcs, not triangle waves: accelerate down (ease_in), decelerate
   up (ease_out). Top y=6, bottom y=120, 1500 ms per half flight. */
static int ball_y(uint32_t t) {
    uint32_t ph = t % 3000u;
    if (ph < 1500u) return 6 + 114 * ease_in((int)(ph * 256u / 1500u)) / 256;
    return 120 - 114 * ease_out((int)((ph - 1500u) * 256u / 1500u)) / 256;
}

/* Brick column the ball is crossing at top bounce k (clamped to the grid). */
static int brick_col_at(uint32_t k) {
    int col = ball_x(k * TOP_PERIOD) / 8;
    return col > BR_COLS - 1 ? BR_COLS - 1 : col;
}

/* ms when brick (c, r) is destroyed by a top bounce (0xFFFFFFFF if never). */
static uint32_t brick_die_ms(int c, int r) {
    for (int k = r * BR_COLS; k < r * BR_COLS + BR_COLS; k++) {
        if (brick_col_at((uint32_t)k) == c) return (uint32_t)k * TOP_PERIOD;
    }
    return 0xFFFFFFFFu;
}

/* Brick (c, r) survives until its death bounce arrives. */
static int brick_alive(uint32_t now, int c, int r) {
    return now < brick_die_ms(c, r);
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
    if (now < 1500u) return 3;
    uint32_t residue = hash32(0xCAF7u) % 5u;
    uint32_t mmax = (now - 1500u) / TOP_PERIOD;
    uint32_t misses = mmax >= residue ? (mmax - residue) / 5u + 1u : 0u;
    return (int)(3u - misses % 4u);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);

    for (int r = 0; r < BR_ROWS; r++) {
        for (int cc = 0; cc < BR_COLS; cc++) {
            uint32_t die = brick_die_ms(cc, r);
            if (now < die) {
                kso_fill_rect(c, cc * 8 + 1, 6 + r * 5, 6, 3, true);
            } else if (now - die < 100u) {
                /* follow-through: 100 ms Bayer dissolve after the hit */
                int lvl = 16 - (int)((now - die) * 16u / 100u);
                dither_fill(c, cc * 8 + 1, 6 + r * 5, 6, 3, lvl);
            }
        }
    }

    /* paddle AI tracks the ball's x one frame late (follow-through) */
    int bx = ball_x(now);
    int px = ball_x(now - 100u) - 6;
    if (px < 0) px = 0;
    if (px > 52) px = 52;
    /* anticipation: rises 1 px in the 100 ms before each bottom bounce */
    int py = 122;
    if (now % 3000u >= 1400u && now % 3000u < 1500u) py = 121;
    /* impact squash: 2 px wider for 100 ms after each bottom bounce */
    int pw = 12;
    if (now % 3000u >= 1500u && now % 3000u < 1600u) { pw = 14; if (px > 50) px = 50; }
    kso_fill_rect(c, px, py, pw, 4, true);

    /* ball trail (fades with age) + ball */
    for (int k = 2; k >= 1; k--) {
        uint32_t pt = now - (uint32_t)k * 100u;
        dither_px(c, ball_x(pt), ball_y(pt), 16 - k * 5);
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
    /* demo ball: gravity arc (ease_in down, ease_out up), 1000 ms per half */
    uint32_t mph = now % 2000u;
    int my = mph < 1000u ? 106 + 18 * ease_in((int)(mph * 256u / 1000u)) / 256
                         : 124 - 18 * ease_out((int)((mph - 1000u) * 256u / 1000u)) / 256;
    kso_fill_circle(c, 56, my, 2, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
