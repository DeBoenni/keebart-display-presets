// Animation: always
/*
 * PoC 2 — "Bounce" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps: the firmware redraws continuously while awake.
 * A ball bounces around the left screen; its speed and the right screen's
 * equalizer both react to typing (wpm + time since last keypress).
 *
 * Motion: eased sine family (kso_sin32, table-interpolated) per MOTION_SPEC.
 *   HERO    = ball: the horizontal ping-pong runs ease-in-out per wall-to-wall
 *             crossing, so it decelerates into each wall instead of moving at
 *             constant velocity; the vertical bounce keeps its parabolic arc.
 *             Anticipation + impact: the ball squashes (rx+1 / ry-1) during
 *             the 100 ms around floor contact and stretches (rx-1 / ry+1) in
 *             fast flight — the design's one "wow" moment.
 *   SUPPORT = EQ bars: each bar reacts 100 ms after its left neighbour
 *             (stagger capped at 500 ms) with an eased recency decay.
 *   TEXTURE = ghost trail: lags the hero by 100/200/300 ms (follow-through)
 *             and fades by Bayer density, never binary on/off.
 *   All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* ---------- motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------- */

/* t in [0,256] -> [0,256]. Quarter-sine decelerate, linearly interpolated
 * between kso_sin32 table entries for full 256-step resolution. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 32u;
    uint32_t frac = (uint32_t)t % 32u;
    int a = kso_sin32(ph);
    int b = kso_sin32(ph + 1u);
    int s = a + ((b - a) * (int)frac) / 32;
    return (s * 256) / 127;
}

/* t in [0,256] -> [0,256]. Accelerate away (mirror of ease_out). */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256]. Half-sine S-curve: 128 - cos(pi*t/256). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 16u;
    uint32_t frac = (uint32_t)t % 16u;
    int a = kso_sin32(ph + 8u);
    int b = kso_sin32(ph + 9u);
    int s = a + ((b - a) * (int)frac) / 16;
    return 128 - (s * 128) / 127;
}

/* 4x4 Bayer ordered dither: simulates opacity levels 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return (int)BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < level;
}

/* ---------- ball ---------- */

#define BALL_R 5

typedef struct {
    int x, y;   /* center */
    int rx, ry; /* squash & stretch radii */
} ball_t;

/* Speed target grows with WPM: 20..140 px/s. */
static uint32_t ball_speed(const kso_state_t *s) {
    uint32_t speed = 20u + (uint32_t)s->wpm * 2u;
    if (speed > 140u) speed = 140u;
    return speed;
}

/* Deterministic ball state at time t: eased horizontal ping-pong, parabolic
 * vertical arc, squash near floor contact, stretch in fast flight. */
static ball_t ball_at(const kso_state_t *s, uint32_t t) {
    ball_t b;
    uint32_t speed = ball_speed(s);
    uint32_t period = 3u + (140u - speed) / 20u;   /* bounce period, seconds */
    uint32_t half_ms = period * 500u;              /* one full parabola */
    int r = BALL_R;

    /* Horizontal: each wall-to-wall crossing eases in and out (decelerate
     * into the wall, accelerate away) instead of constant velocity. */
    uint32_t span_x = KSO_WIDTH - 2u * (uint32_t)r - 1u;
    uint32_t cross_ms = span_x * 1000u / speed;
    if (cross_ms == 0u) cross_ms = 1u;
    uint32_t seg = t / cross_ms;
    uint32_t local = t % cross_ms;
    int eased = ease_in_out((int)(local * 256u / cross_ms));
    int pos = eased * (int)span_x / 256;
    b.x = ((seg & 1u) != 0u ? (int)span_x - pos : pos) + r;

    /* Vertical: parabolic arc, apex at y=8, floor at y=118. */
    uint32_t apex = 8u, floor_y = 118u;
    uint32_t h = floor_y - apex;
    uint32_t u = (t % half_ms) * 1000u / half_ms;  /* 0..1000 within cycle */
    int by = (int)floor_y - (int)(4u * h * u * (1000u - u) / 1000000u);
    if (by < (int)apex) by = (int)apex;
    b.y = by;

    /* Squash & stretch (1 px steps per the spec): 100 ms around floor
     * contact squashes — anticipation before the bounce, impact on landing;
     * fast flight stretches. */
    uint32_t to_floor = (u < 500u ? u : 1000u - u) * half_ms / 1000u;
    if (to_floor < 100u) {
        b.rx = r + 1;
        b.ry = r - 1;
    } else if (u > 250u && u < 750u) {
        b.rx = r - 1;
        b.ry = r + 1;
    } else {
        b.rx = r;
        b.ry = r;
    }
    return b;
}

static void fill_ellipse(kso_canvas_t *c, int cx, int cy, int rx, int ry, bool on) {
    for (int dy = -ry; dy <= ry; dy++) {
        for (int dx = -rx; dx <= rx; dx++) {
            if (dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry) {
                kso_px(c, cx + dx, cy + dy, on);
            }
        }
    }
}

static void render_ball(kso_canvas_t *c, const kso_state_t *s) {
    /* Follow-through / texture: ghost trail lags the hero by 100/200/300 ms
     * and fades by Bayer density instead of binary on/off. */
    for (int k = 3; k >= 1; k--) {
        uint32_t back = (uint32_t)k * 100u;
        uint32_t past = s->now_ms > back ? s->now_ms - back : 0u;
        ball_t g = ball_at(s, past);
        int level = 12 - k * 3;                     /* 9, 6, 3 */
        for (int dy = -g.ry; dy <= g.ry; dy++) {
            for (int dx = -g.rx; dx <= g.rx; dx++) {
                if (dx * dx * g.ry * g.ry + dy * dy * g.rx * g.rx
                        <= g.rx * g.rx * g.ry * g.ry
                    && dither_on(g.x + dx, g.y + dy, level)) {
                    kso_px(c, g.x + dx, g.y + dy, true);
                }
            }
        }
    }

    ball_t b = ball_at(s, s->now_ms);
    fill_ellipse(c, b.x, b.y, b.rx, b.ry, true);
    /* highlight */
    kso_px(c, b.x - 1, b.y - 2, false);
    kso_px(c, b.x - 2, b.y - 1, false);

    /* frame border + speed readout */
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 1, n, false);
}

/* ---------- equalizer (right half) ---------- */

static void render_eq(kso_canvas_t *c, const kso_state_t *s) {
    /* 8 bars. Stagger: bar i reacts 100 ms after its left neighbour, capped
     * at 500 ms total. The recency bonus decays on an eased curve (fast
     * response, gentle settle) instead of a linear ramp. */
    for (int i = 0; i < 8; i++) {
        uint32_t stagger = (uint32_t)(i < 5 ? i : 5) * 100u;
        uint32_t energy = 0;
        if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
            uint32_t since = s->now_ms - s->last_press_ms;
            uint32_t t = since > stagger ? since - stagger : 0u;
            if (t < 3000u) {
                /* ease-in on the remaining fraction: fast response, gentle
                 * settle as the bonus decays to zero */
                int eased = ease_in((int)((3000u - t) * 256u / 3000u));
                energy = (uint32_t)(eased * 6 / 256);   /* 0..6 */
            }
        }
        uint32_t phase = s->now_ms / 100u + (uint32_t)i * 4u;
        int wave = kso_sin32(phase) * 20 / 127;             /* -20..20 */
        int h = 14 + wave / 2 + (int)(energy * (uint32_t)((i % 3) + 1));
        if (h > 100) h = 100;
        if (h < 4) h = 4;
        int x = 3 + i * 8;
        kso_fill_rect(c, x, 120 - h, 5, h, true);
    }
    kso_hline(c, 0, 121, 64, true);

    kso_draw_text_centered(c, 32, 2, "ENERGY", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 110, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_ball(c, s);
    else render_eq(c, s);
}
