// Animation: always
/*
 * PoC 13 — "Pong Rally" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: one pong rally shared by both OLED halves — the court is
 * 128 px wide, so the ball physically crosses the seam from the left screen
 * to the right one. Each half runs its own AI paddle that chases the ball
 * with a speed limit, so rallies can be lost and re-served. Simulation
 * state is static and only advances when now_ms moves strictly forward, so
 * the same now_ms always renders the same frame. wpm only shortens the ball
 * tick (speed), never the layout.
 *
 * Left:  left paddle, ball plus trail while the ball is on this half,
 *        court rails with marching seam dashes, L:R score.
 * Right: right paddle, big rally counter, best-rally readout, ball plus
 *        trail while the ball is on this half.
 *
 * Motion: paddles ease into each tracking step (ease_out sub-tick
 *   interpolation) instead of jumping 2 px per tick; the ball keeps linear
 *   flight (physics). Follow-through: trail dots fade with age via Bayer
 *   dither. Anticipation: a 1-tick hold at the centre before each serve.
 *   Hero = ball, support = paddles, texture = Bayer-dithered run light.
 *   Sim step quantized to 100/200 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (paddle tracking). */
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

#define COURT_TOP 16
#define COURT_BOT 111
#define PAD_HALF  7
#define PAD_L_X   2     /* left paddle left edge, left half */
#define PAD_R_X   58    /* right paddle left edge, right half (local) */
#define WORLD_W   128   /* court spans both 64 px halves */
#define TRAIL_N   4

static int      ball_x, ball_y, ball_vx, ball_vy;
static int      pad_l, pad_r;
static int      pad_l_prev, pad_r_prev;   /* motion: sub-tick paddle easing */
static int      serve_hold;                /* motion: 1-tick serve anticipation */
static uint32_t last_step_ms;
static int      trail_x[TRAIL_N], trail_y[TRAIL_N];
static uint32_t rally, best, score_l, score_r, sim_step, sim_last;
static uint8_t  sim_init;

static int iabs(int v) { return v < 0 ? -v : v; }

static int ball_speed(void) {
    return 2 + (rally >= 12u ? 1 : 0) + (rally >= 30u ? 1 : 0);
}

/* AI paddle: chase the ball but never faster than 2 px per tick. */
static void move_pad(int *pad, int target) {
    if (target > *pad + 2) *pad += 2;
    else if (target < *pad - 2) *pad -= 2;
    if (*pad < COURT_TOP + PAD_HALF) *pad = COURT_TOP + PAD_HALF;
    if (*pad > COURT_BOT - PAD_HALF) *pad = COURT_BOT - PAD_HALF;
}

static void respawn(void) {
    ball_x = WORLD_W / 2;
    ball_y = 32 + (int)((sim_step * 7u) % 48u);
    ball_vx = (sim_step & 1u) ? ball_speed() : -ball_speed();
    ball_vy = (sim_step & 2u) ? 2 : -2;
    rally = 0;
    serve_hold = 1;   /* anticipation: hold one tick at the centre before launch */
}

static void sim_step_one(void) {
    sim_step++;
    for (int i = TRAIL_N - 1; i > 0; i--) {
        trail_x[i] = trail_x[i - 1];
        trail_y[i] = trail_y[i - 1];
    }
    trail_x[0] = ball_x;
    trail_y[0] = ball_y;

    pad_l_prev = pad_l;
    pad_r_prev = pad_r;
    move_pad(&pad_l, ball_y);
    move_pad(&pad_r, ball_y);

    if (serve_hold > 0) { serve_hold--; return; }   /* anticipation hold */

    ball_x += ball_vx;
    ball_y += ball_vy;
    if (ball_y < COURT_TOP + 2) { ball_y = COURT_TOP + 2; ball_vy = -ball_vy; }
    if (ball_y > COURT_BOT - 2) { ball_y = COURT_BOT - 2; ball_vy = -ball_vy; }

    /* left paddle occupies world x 2..4 */
    if (ball_vx < 0 && ball_x <= PAD_L_X + 4 && ball_x > PAD_L_X - 2 &&
        iabs(ball_y - pad_l) <= PAD_HALF + 2) {
        ball_vx = ball_speed();
        ball_x = PAD_L_X + 5;
        rally++;
        if (rally > best) best = rally;
    }
    /* right paddle occupies world x 122..124 */
    if (ball_vx > 0 && ball_x + 2 >= WORLD_W - 6 && ball_x < WORLD_W - 2 &&
        iabs(ball_y - pad_r) <= PAD_HALF + 2) {
        ball_vx = -ball_speed();
        ball_x = WORLD_W - 7;
        rally++;
        if (rally > best) best = rally;
    }
    if (ball_x < 0) { score_r++; respawn(); }
    if (ball_x > WORLD_W - 1) { score_l++; respawn(); }
}

/* Advance the simulation only when the clock moved strictly forward. */
static void sim_advance(const kso_state_t *s) {
    if (!sim_init) {
        sim_init = 1;
        ball_x = 40;
        ball_y = 64;
        ball_vx = 2;
        ball_vy = 2;
        pad_l = 64;
        pad_r = 64;
        serve_hold = 1;
    }
    if (s->now_ms <= sim_last) return;
    uint32_t step_ms = (s->wpm < 100u) ? 200u : 100u;   /* quantized to 100 ms */
    last_step_ms = step_ms;
    uint32_t steps = (s->now_ms - sim_last) / step_ms;
    if (steps > 512u) steps = 512u;   /* bound catch-up work; 512 ticks cover 20 s+ */
    for (uint32_t i = 0; i < steps; i++) sim_step_one();
    sim_last += steps * step_ms;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* 5x7 glyphs scaled 2x for the rally counter. */
static void draw_big2(kso_canvas_t *c, int x, int y, const char *t) {
    for (; *t; t++, x += 12) {
        unsigned char u = (unsigned char)*t;
        if (u < 32u || u > 126u) u = (unsigned char)'?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((g[col] & (uint8_t)(1u << row)) != 0u)
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* Court rails plus marching dashes at the seam edge of this half. */
static void draw_court(kso_canvas_t *c, const kso_state_t *s, int seam_x) {
    kso_rect(c, 2, COURT_TOP, 60, COURT_BOT - COURT_TOP + 1, true);
    uint32_t shift = s->now_ms / 60u;
    for (int y = COURT_TOP + 2; y <= COURT_BOT - 2; y += 2) {
        if (((uint32_t)y + shift) % 8u < 4u) kso_px(c, seam_x, y, true);
    }
}

/* Ball and trail, drawn on the half that currently holds them. */
static void draw_ball_side(kso_canvas_t *c, int world_off) {
    for (int i = TRAIL_N - 1; i >= 0; i--) {
        int x = trail_x[i] - world_off;
        /* follow-through: trail dots fade with age via Bayer dither */
        if (x >= 0 && x < (int)KSO_WIDTH) dither_px(c, x, trail_y[i], 16 - i * 4);
    }
    int x = ball_x - world_off;
    if (x >= 0 && x < (int)KSO_WIDTH) kso_fill_circle(c, x, ball_y, 2, true);
}

/* Run light: Bayer-dithered breathing pulse on the 100 ms grid (texture). */
static void run_light(kso_canvas_t *c, uint32_t now_ms) {
    int lvl = 8 + kso_sin32(now_ms / 100u) * 8 / 127;   /* 0..16 */
    kso_rect(c, 58, 120, 4, 4, true);
    for (int j = 1; j < 3; j++)
        for (int i = 1; i < 3; i++)
            dither_px(c, 58 + i, 120 + j, lvl);
}

/* Sub-tick render fraction (0..256) since the last whole sim step. */
static int sim_frac(const kso_state_t *s) {
    if (last_step_ms == 0u) return 256;
    uint32_t el = s->now_ms - sim_last;
    if (el >= last_step_ms) return 256;
    return (int)(el * 256u / last_step_ms);
}

/* Paddle render position: eases into each tracking step (ease_out). */
static int pad_render(int prev, int cur, int fr) {
    return prev + (cur - prev) * ease_out(fr) / 256;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    sim_advance(s);
    kso_draw_text_centered(c, 32, 2, "PONG", true);
    draw_court(c, s, 59);
    kso_fill_rect(c, PAD_L_X, pad_render(pad_l_prev, pad_l, sim_frac(s)) - PAD_HALF,
                  3, PAD_HALF * 2 + 1, true);
    draw_ball_side(c, 0);
    kso_hline(c, 2, 117, 60, true);
    kso_draw_text(c, 2, 120, "L", true);
    draw_u32(c, 10, 120, score_l % 10000u);
    kso_draw_text(c, 32, 120, "R", true);
    draw_u32(c, 40, 120, score_r % 10000u);
    run_light(c, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    sim_advance(s);
    kso_draw_text_centered(c, 32, 2, "RALLY", true);
    char n[4] = {
        (char)('0' + (rally / 100u) % 10u),
        (char)('0' + (rally / 10u) % 10u),
        (char)('0' + rally % 10u),
        '\0'
    };
    draw_big2(c, 15, 12, n);
    draw_court(c, s, 4);
    kso_fill_rect(c, PAD_R_X, pad_render(pad_r_prev, pad_r, sim_frac(s)) - PAD_HALF,
                  3, PAD_HALF * 2 + 1, true);
    draw_ball_side(c, WORLD_W / 2);
    kso_hline(c, 2, 117, 60, true);
    kso_draw_text(c, 2, 120, "BEST", true);
    draw_u32(c, 32, 120, best % 10000u);
    run_light(c, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
