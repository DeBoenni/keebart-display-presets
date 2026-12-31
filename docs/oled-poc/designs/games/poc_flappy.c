// Animation: always
/*
 * PoC 43 — "Gap Flyer" (OLED 64x128, Sofle Choc Pro).
 *
 * Self-playing Flappy-style gap flyer, fully closed-form in s->now_ms:
 * the bird bobs on a 32-step sine at fixed x=14 while pipe columns
 * scroll left; each pipe's gap centre comes from hash32 of its world
 * column index, so gaps stay stable as pipes cross the screen. Passing
 * a pipe scores a point; overlapping a pipe resets the score to 0.
 * No statics, no floating point, no heap.
 *
 * Left:  playfield — border, scrolling pipes with lips, bobbing bird, ground.
 * Right: SCORE in big digits, BEST, animated FLAP hint arrow, WPM readout.
 *
 * Inspired by physics/particles.py (projectile velocity/gravity feel) from
 * the TurtleAnimations reference repo, re-expressed as pure functions of now_ms.
 */
#include "oled_canvas.h"

#define PIPE_SPACING 20
#define PIPE_W 8
#define GAP_HALF 11
#define BIRD_X 14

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

static int pipe_gap(int k) {
    return 24 + (int)(hash32((uint32_t)k ^ 0xF1A9u) % 80u);
}

static int bird_y(uint32_t now) {
    return 64 + kso_sin32(now / 28u) * 36 / 127;
}

/* Score + collision flag, shared by both halves so they agree. */
static uint32_t game_score(uint32_t now, int *collide) {
    int scroll = (int)(now / 30u);
    int by = bird_y(now);
    int k0 = scroll / PIPE_SPACING - 4;
    int col = 0;
    for (int k = k0; k <= k0 + 8; k++) {
        int sx = k * PIPE_SPACING - scroll;
        if (sx <= -PIPE_W || sx >= (int)KSO_WIDTH) continue;
        if (sx + PIPE_W >= BIRD_X - 3 && sx <= BIRD_X + 3) {
            int gy = pipe_gap(k);
            if (by - 3 < gy - GAP_HALF || by + 3 > gy + GAP_HALF) col = 1;
        }
    }
    *collide = col;
    if (col) return 0u;
    return ((now / 30u + 6u) / PIPE_SPACING) % 100u;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int scroll = (int)(now / 30u);
    int by = bird_y(now);
    int collide;
    game_score(now, &collide);

    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    kso_hline(c, 0, 124, (int)KSO_WIDTH, true);

    int k0 = scroll / PIPE_SPACING - 4;
    for (int k = k0; k <= k0 + 8; k++) {
        int sx = k * PIPE_SPACING - scroll;
        if (sx <= -PIPE_W || sx >= (int)KSO_WIDTH) continue;
        int gy = pipe_gap(k);
        kso_fill_rect(c, sx, 0, PIPE_W, gy - GAP_HALF, true);
        kso_fill_rect(c, sx, gy + GAP_HALF, PIPE_W, (int)KSO_HEIGHT - (gy + GAP_HALF), true);
        kso_fill_rect(c, sx - 1, gy - GAP_HALF - 2, PIPE_W + 2, 3, true);
        kso_fill_rect(c, sx - 1, gy + GAP_HALF, PIPE_W + 2, 3, true);
    }

    if (collide) {
        kso_rect(c, BIRD_X - 3, by - 3, 7, 7, true);
        kso_line(c, BIRD_X - 3, by - 3, BIRD_X + 3, by + 3, true);
        kso_line(c, BIRD_X + 3, by - 3, BIRD_X - 3, by + 3, true);
    } else {
        kso_fill_circle(c, BIRD_X, by, 3, true);
        kso_px(c, BIRD_X + 2, by - 1, false);
        if ((now / 150u) & 1u) {
            kso_px(c, BIRD_X - 3, by + 1, true);
            kso_px(c, BIRD_X - 2, by + 2, true);
        } else {
            kso_px(c, BIRD_X - 3, by - 1, true);
            kso_px(c, BIRD_X - 2, by - 2, true);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int collide;
    uint32_t score = game_score(now, &collide);
    uint32_t seedbest = 17u + hash32(0xB357u) % 30u;
    uint32_t best = score > seedbest ? score : seedbest;

    kso_draw_text_centered(c, 32, 4, collide ? "BONK!" : "SCORE", true);
    draw_big(c, 32, 16, score);

    kso_hline(c, 4, 46, 56, true);
    kso_draw_text(c, 2, 54, "BEST", true);
    draw_u32(c, 40, 54, best);

    kso_hline(c, 4, 66, 56, true);
    kso_draw_text(c, 2, 74, "FLAP", true);
    int ay = 92 + kso_sin32(now / 20u) * 10 / 127;
    kso_draw_char(c, 30, ay, '^', true);
    kso_draw_char(c, 30, ay + 8, '^', true);

    kso_hline(c, 4, 112, 56, true);
    kso_draw_text(c, 2, 118, "WPM", true);
    draw_u32(c, 32, 118, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
