// Animation: always
/*
 * PoC — "Sine Worms" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-mode screensaver: never throttles, never sleeps, it just keeps
 * swimming. Fully stateless — every frame is a pure function of
 * (state, now_ms), so the same inputs always produce the same bytes and a
 * now_ms jump simply teleports the scene instead of corrupting it.
 *
 * The trick: a worm's body is the head's own recent past. The head rides a
 * fixed two-sine path, and body segment i (i = 1..13) is the SAME path
 * evaluated at now_ms - i*seg_dt. The trail therefore needs no history
 * buffer: each segment is one re-evaluation of the head formula further back.
 *
 * Motion: the two-sine path already gives every worm a natural arc (no
 *   straight-line motion anywhere). HERO = worm 0 (boldest: radius-2 head,
 *   first to react). SUPPORT = worms 1..3, each reacting 100 ms after the
 *   previous one (stagger). TEXTURE = slow Bayer-dithered bubbles rising in
 *   the background (linear rise is fine for an ambient loop).
 *   Anticipation: on each press a worm bunches up for 100 ms (body segments
 *   sample only 60 ms of history — a crouch) before surging. Follow-through:
 *   the surge over-extends for 100 ms (140 ms sampling), the speed boost then
 *   eases back over 500 ms on an ease-out curve, and the tail segments fade
 *   out via Bayer dither. Speed is a continuous function of wpm (no step
 *   change, so no teleporting). All durations are multiples of 100 ms.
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

#define WORM_COUNT 4
#define SEG_COUNT  13
#define SEG_DT     100u  /* ms of head history per body segment (1 frame) */

/* Head position of worm j at time t on the shared sine path. */
static void worm_pos(int j, uint32_t t, uint32_t div_x, uint32_t div_y, int *x, int *y) {
    *x = 32 + kso_sin32(t / div_x + (uint32_t)j * 8u) * 26 / 127;
    *y = 64 + kso_sin32(t / div_y + (uint32_t)j * 13u) * 52 / 127;
}

/* Swim speed is continuous in wpm: the phase divisor shrinks smoothly from
 * 90 ms (idle) to 45 ms (120+ wpm) — no step change, so no teleporting. */
static uint32_t worm_div_x(const kso_state_t *s) {
    uint32_t wpm = (uint32_t)s->wpm;
    if (wpm > 120u) wpm = 120u;
    return 90u - wpm * 45u / 120u;
}

static uint32_t worm_div_y(const kso_state_t *s) {
    uint32_t wpm = (uint32_t)s->wpm;
    if (wpm > 120u) wpm = 120u;
    return 130u - wpm * 65u / 120u;
}

/* Press response for worm j (staggered j*100 ms after the press):
 *   first 100 ms   anticipation: body bunches (60 ms sampling) — the crouch
 *   next 100 ms    follow-through: over-extension (140 ms sampling)
 *   afterwards     settled back to SEG_DT */
static uint32_t worm_seg_dt(const kso_state_t *s, int j) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return SEG_DT;
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t delay = (uint32_t)j * 100u;
    if (age < delay) return SEG_DT;
    uint32_t a = age - delay;
    if (a < 100u) return 60u;
    if (a < 200u) return 140u;
    return SEG_DT;
}

/* Ease-out speed surge after the press (follow-through settle): full boost
 * on the response frame, decaying gently to zero over 500 ms. */
static uint32_t worm_surge(const kso_state_t *s, int j) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0u;
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t delay = (uint32_t)j * 100u;
    if (age < delay) return 0u;
    uint32_t a = age - delay;
    if (a >= 500u) return 0u;
    int boost = 256 - ease_out((int)(a * 256u / 500u));
    return (uint32_t)(boost * 10 / 256);   /* 0..10 ms off the divisor */
}

/* One worm: filled head (radius 2 for the hero, 1 for support worms), then
 * SEG_COUNT trailing segments, each the head path sampled further into the
 * past. Odd segments are filled discs, even ones hollow rings; the radius
 * steps 2 -> 1 mid-tail and the last segments fade out via Bayer dither. */
static void draw_worm(kso_canvas_t *c, const kso_state_t *s, int j, bool hero,
                      uint32_t div_x, uint32_t div_y) {
    uint32_t surge = worm_surge(s, j);
    div_x = div_x > surge + 30u ? div_x - surge : 30u;
    div_y = div_y > surge + 30u ? div_y - surge : 30u;
    uint32_t seg_dt = worm_seg_dt(s, j);

    int hx, hy;
    worm_pos(j, s->now_ms, div_x, div_y, &hx, &hy);
    kso_fill_circle(c, hx, hy, hero ? 2 : 1, true);

    for (int i = 1; i <= SEG_COUNT; i++) {
        uint32_t back = (uint32_t)i * seg_dt;
        uint32_t t = s->now_ms > back ? s->now_ms - back : 0u;
        int sx, sy;
        worm_pos(j, t, div_x, div_y, &sx, &sy);
        int r = (i * 2 <= SEG_COUNT) ? 2 : 1;
        if (i > SEG_COUNT - 4) {
            /* tail follow-through: last segments fade via Bayer density */
            int level = 16 - (i - (SEG_COUNT - 4)) * 5;
            if (level < 1) level = 1;
            for (int dy = -r; dy <= r; dy++) {
                for (int dx = -r; dx <= r; dx++) {
                    if (dx * dx + dy * dy > r * r) continue;
                    if (dither_on(sx + dx, sy + dy, level)) {
                        kso_px(c, sx + dx, sy + dy, true);
                    }
                }
            }
        } else {
            kso_fill_circle(c, sx, sy, r, true);
            if ((i & 1) == 0) kso_fill_circle(c, sx, sy, r - 1, false);
        }
    }
}

static void draw_worms(kso_canvas_t *c, const kso_state_t *s,
                       uint32_t div_x, uint32_t div_y) {
    for (int j = 0; j < WORM_COUNT; j++) {
        draw_worm(c, s, j, j == 0, div_x, div_y);
    }
}

/* TEXTURE layer: slow dithered bubbles drifting up the background. */
static void draw_bubbles(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 6u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = 4 + (int)((h >> 8) % 56u);
        uint32_t rise = 4000u + (h % 3u) * 1000u;       /* 4..6 s loop */
        uint32_t p = (now_ms + (h >> 16)) % rise;
        int y = 124 - (int)(p * 110u / rise);
        int level = 3 + (int)((h >> 4) & 3u);           /* 3..6 density */
        if (dither_on(x, y, level)) kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_bubbles(c, s->now_ms);
    /* Left half swims at base speed; presses still trigger the staggered
     * crouch/surge response inside draw_worm. */
    draw_worms(c, s, 90u, 130u);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 2, lname, true);
    kso_draw_text_centered(c, 32, 120, "WORMS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_bubbles(c, s->now_ms);
    /* Right half: swim speed scales continuously with wpm. */
    draw_worms(c, s, worm_div_x(s), worm_div_y(s));

    /* 1 px frame border, drawn over the worms for a crisp window edge. */
    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);

    char line[9];
    line[0] = 'W';
    line[1] = 'P';
    line[2] = 'M';
    line[3] = ' ';
    line[4] = (char)('0' + (s->wpm / 100u) % 10u);
    line[5] = (char)('0' + (s->wpm / 10u) % 10u);
    line[6] = (char)('0' + s->wpm % 10u);
    line[7] = '\0';
    kso_draw_text_centered(c, 32, 119, line, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
