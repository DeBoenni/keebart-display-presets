// Animation: always
/*
 * PoC 64 — "Flow Field" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: an animated curl vector field. The arrow direction at
 * (x, y) comes from sin/cos of x, y and t, all integer via the 32-step
 * sine table: vx = sin(3y + t), vy = cos(5x + t). Inspired by
 * TurtleAnimations physics/vectors.py (curl field vx = sin(y + t),
 * vy = cos(x + t) drawn as arrows on a grid).
 *
 * Left:  8 x 15 grid of short arrows following the live field.
 * Right: three streamlines advected along the same field, plus a flow
 *        speed readout derived from WPM and typing recency.
 *
 * Motion: the field clock is quantized to 100 ms (one phase step per
 * frame). Hero: the arrow wave (left) / the streamlines (right).
 * Support: speed + WPM readouts. Texture: the grid itself. The arrows
 * breathe with an ease-in-out length pulse (2 s cycle) staggered 100 ms
 * per diagonal, capped at 500 ms — a slow wave travelling through the
 * grid instead of robotic uniform motion. Streamlines fade in from their
 * seed over the first 8 advection steps via Bayer dither (eased
 * entrance). Restraint: the speed bars encode telemetry, so they keep
 * exact heights — no overshoot on data.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* Curl field, integer only. t is ms; phases auto-wrap inside kso_sin32.
 * The time term advances one phase step per 100 ms (quantized). */
static void field(int xp, int yp, uint32_t t, int *vx, int *vy) {
    *vx = kso_sin32((uint32_t)(yp * 3) + t / 100u);
    *vy = kso_sin32((uint32_t)(xp * 5) + 8u + t / 100u);   /* +8 = cos */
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

/* Flow speed 1..8 from WPM plus a typing-recency gust (500 ms steps). */
static int flow_speed(const kso_state_t *s) {
    int spd = 1 + (int)s->wpm / 15;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2000u) spd += (int)((2000u - since) / 500u);
    }
    if (spd > 8) spd = 8;
    return spd;
}

static void render_grid(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    kso_draw_text_centered(c, 32, 2, "FLOW", true);
    for (int i = 0; i < 8; i++) {
        for (int j = 0; j < 15; j++) {
            int x = 4 + i * 8, y = 12 + j * 8;
            int vx, vy;
            field(x, y, t, &vx, &vy);
            /* Eased breathing length (2 s cycle), staggered 100 ms per
             * diagonal, capped at 500 ms — a wave through the grid. */
            uint32_t cyc = (t + (uint32_t)((i + j) % 5) * 100u) % 2000u;
            int pulse = cyc < 1000u ? kmo_ease_in_out(cyc, 1000u)
                                    : kmo_ease_in_out(2000u - cyc, 1000u);
            int len = 3 + pulse * 3 / 1000;              /* 3..6 px */
            int dx = vx * len / 127;
            int dy = vy * len / 127;
            kso_line(c, x, y, x + dx, y + dy, true);
            kso_px(c, x + dx, y + dy, true);                 /* head nub */
            kso_px(c, x + dx + (dy >= 0 ? 1 : -1), y + dy, true);
        }
    }
}

static void render_streams(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int seeds[3][2] = { {16, 28}, {48, 62}, {28, 100} };

    kso_draw_text_centered(c, 32, 2, "FLOW", true);

    /* three streamlines advected along the field, 1/8 px fixed point;
     * the first 8 steps fade in from the seed via Bayer dither. */
    for (int k = 0; k < 3; k++) {
        int x = seeds[k][0] * 8, y = seeds[k][1] * 8;
        for (int st = 0; st < 64; st++) {
            int vx, vy;
            field(x >> 3, y >> 3, t, &vx, &vy);
            int nx = x + vx * 8 / 127;
            int ny = y + vy * 8 / 127;
            if (st < 8) {
                kmo_line_d(c, x >> 3, y >> 3, nx >> 3, ny >> 3, 4 + st * 12 / 8);
            } else {
                kso_line(c, x >> 3, y >> 3, nx >> 3, ny >> 3, true);
            }
            x = nx;
            y = ny;
        }
        kso_fill_circle(c, seeds[k][0], seeds[k][1], 2, true);  /* seed dot */
    }

    int spd = flow_speed(s);
    kso_draw_text(c, 2, 108, "SPD", true);
    draw_u32(c, 26, 108, (uint32_t)spd);
    kso_draw_text(c, 2, 118, "WPM", true);
    draw_u32(c, 26, 118, (uint32_t)s->wpm);
    for (int i = 0; i < 8; i++) {
        int h = (i < spd) ? 5 : 1;
        kso_fill_rect(c, 44 + i * 2, 124 - h, 2, h, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_grid(c, s);
    else render_streams(c, s);
}
