// Animation: balanced
/*
 * PoC 65 — "Orbit Well" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: redraws on activity and periodically while awake. 24
 * particles ride analytic orbits around the center; the gravity well depth
 * grows with recent typing: depth = f(now_ms - last_press_ms) plus a WPM
 * share. A deeper well pulls orbits inward and speeds them up. Inspired by
 * TurtleAnimations physics/interactions.py (mouse gravity well: particles
 * spawned on rings with tangential velocity, attracted to the center with
 * damping) — here the "mouse" is your typing.
 *
 * Left:  orbiting particles over two dashed guide rings + center mass.
 * Right: well-depth gauge (0..8 blocks), WPM digits, last-key chip.
 *
 * Motion: orbit periods quantized to 100 ms multiples (1.5..6.4 s) and
 * sampled on 100 ms frames. Hero: the orbiting particles. Support: depth
 * gauge, WPM/KEY readouts, spinner. Texture: the guide rings, now drawn at
 * Bayer density 8 so they sit back behind the particles. The steppy
 * recency depth ((4000-since)/500) becomes a smooth ease-out decay over
 * 4000 ms (kmo_ease_out_long) — the well recoils gently after typing stops
 * (follow-through of typing energy). Trails are quantized to 100/200 ms
 * behind each particle and Bayer-faded (levels 6/3) instead of one solid
 * pixel. Stagger: every particle's radius, period and phase come from its
 * own hash — the swarm is permanently staggered. Restraint: the gauge and
 * readouts are telemetry and keep exact values.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define OW_N 24u

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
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

/* Well depth 0..8: eased typing recency (ease-out decay over 4000 ms)
 * plus wpm/40, capped. Replaces the old steppy (4000-since)/500 ramp. */
static int well_depth(const kso_state_t *s) {
    int d = 0;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 4000u) {
            d = 8 * (1000 - kmo_ease_out_long(since, 4000u)) / 1000;
        }
    }
    d += (int)s->wpm / 40;
    if (d > 8) d = 8;
    return d;
}

/* Orbiting particle position in 1/256 px at time t. Period is a multiple
 * of 100 ms (1.5..6.4 s); deeper well = smaller radius, faster orbit. */
static void orb_xy(uint32_t i, uint32_t t, int depth, int *x256, int *y256) {
    uint32_t h = hash32(i * 40503u + 77u);
    int r0 = 10 + (int)(h % 36u);                          /* 10..45 px */
    uint32_t period = 1500u + ((h >> 8) % 50u) * 100u;     /* 1.5..6.4 s */
    uint32_t ph0 = (h >> 16) & 31u;
    int r = r0 - depth * 3;
    if (r < 6) r = 6;
    uint32_t pe = period * 8u / (8u + (uint32_t)depth);   /* deeper = faster */
    uint32_t ph = ph0 + ((t % pe) * 32u) / pe;
    *x256 = (int)(32u * 256u) + kso_sin32(ph) * (r * 256) / 127;
    *y256 = (int)(64u * 256u) + kso_sin32(ph + 8u) * (r * 256) / 127;
}

static void render_orbits(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int depth = well_depth(s);

    /* dashed guide rings at Bayer density 8 (texture layer) */
    for (uint32_t a = 0u; a < 32u; a += 2u) {
        kmo_dither_px(c, 32 + kso_sin32(a) * 18 / 127, 64 + kso_sin32(a + 8u) * 18 / 127, 8);
        kmo_dither_px(c, 32 + kso_sin32(a) * 36 / 127, 64 + kso_sin32(a + 8u) * 36 / 127, 8);
    }
    kso_fill_circle(c, 32, 64, 3, true);
    kso_px(c, 31, 63, false);

    for (uint32_t i = 0u; i < OW_N; i++) {
        int x256, y256;
        orb_xy(i, t, depth, &x256, &y256);
        int x = x256 >> 8, y = y256 >> 8;
        kso_fill_rect(c, x, y, 2, 2, true);
        /* Follow-through: Bayer-faded trail 100/200 ms behind the particle. */
        orb_xy(i, t - 100u, depth, &x256, &y256);
        kmo_dither_px(c, x256 >> 8, y256 >> 8, 6);
        orb_xy(i, t - 200u, depth, &x256, &y256);
        kmo_dither_px(c, x256 >> 8, y256 >> 8, 3);
    }

    kso_draw_text_centered(c, 32, 2, "WELL", true);
    kso_draw_text(c, 2, 118, "D", true);
    draw_u32(c, 10, 118, (uint32_t)depth);
}

static void render_gauge(kso_canvas_t *c, const kso_state_t *s) {
    int depth = well_depth(s);

    kso_draw_text_centered(c, 32, 2, "WELL", true);

    /* vertical depth gauge: frame y 16..119, 8 blocks of 10 px */
    kso_rect(c, 6, 16, 14, 104, true);
    int h = depth * 10;
    if (h > 0) kso_fill_rect(c, 8, 118 - h, 10, h, true);
    for (int b = 1; b < 8; b++) kso_hline(c, 8, 118 - b * 10, 10, true);
    /* dark scan marker sweeping down the filled gauge (visible on the bar);
     * quantized to one row per 100 ms frame */
    int ym = 20 + (int)((s->now_ms / 100u) % 96u);
    kso_hline(c, 8, ym, 10, false);
    /* spinner dot top-right so the half animates even at depth 0;
     * quantized to 200 ms per step */
    {
        uint32_t sp = ((s->now_ms / 200u) & 3u) * 8u;
        kso_px(c, 56 + kso_sin32(sp) * 4 / 127, 8 + kso_sin32(sp + 8u) * 4 / 127, true);
    }

    kso_draw_text(c, 26, 20, "DEPTH", true);
    draw_u32(c, 26, 30, (uint32_t)depth);
    kso_draw_text(c, 26, 48, "WPM", true);
    draw_u32(c, 26, 58, (uint32_t)s->wpm);

    kso_draw_text(c, 2, 108, "KEY", true);
    kso_draw_text(c, 26, 108, s->last_key[0] ? s->last_key : "-", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_orbits(c, s);
    else render_gauge(c, s);
}
