// Animation: always
/*
 * PoC 206 — "Volcano" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-on eruption scene. Left: mountain silhouette with a glowing crater,
 * a flickering lava channel down the slope, and smoke puffs rising. Right:
 * an eruption column of ballistic particles (integer parabolas) above a
 * small cone, plus slow ash rain. A press within 1.2 s triggers an eruption
 * burst; wpm = plume height.
 *
 * Left:  big mountain silhouette, flickering crater glow, lava channel,
 *        rising smoke rings, ground, WPM readout.
 * Right: small cone + ballistic eruption column, press-triggered burst
 *        shower, slow ash rain, WPM readout.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms and all particle motion is quantized to 100 ms frames.
 *   HERO    — an eruption surge every 6000 ms: 100 ms anticipation (the
 *             crater glow dims), a 500 ms ease-out swell (glow + plume
 *             height), a 300 ms hold, then a 400 ms ease-in-out settle.
 *             A keypress burst is the event-driven hero on the right.
 *   SUPPORT — ballistic particles fly true integer parabolas and fade
 *             through Bayer dither as they fall; smoke puffs rise on
 *             ease-out curves, staggered 200 ms apart, and fade as they
 *             climb; the lava channel fades down the slope through Bayer.
 *   TEXTURE — ash rain falls on a quantized 200 ms loop; the crater halo
 *             flickers through Bayer density on a 100 ms sine.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define VOL_CYCLE 6000u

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

/* Thin ring (smoke puff), drawn through Bayer dither so `level` fades it. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) px_dither(c, cx + dx, cy + dy, level);
        }
    }
}

/* Eruption surge envelope; e = ms into the 6000 ms cycle.
 * [0,100) anticipation -1 (glow dims), [100,600) ease-out swell -1 -> +4,
 * [600,900) hold +4, [900,1300) ease-in-out settle -> 0, else rest. */
static int surge_of(uint32_t e) {
    if (e < 100u) return -1;                       /* anticipation */
    if (e < 600u) {
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -1 + (5 * t) / 256;
    }
    if (e < 900u) return 4;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 4 - (4 * t) / 256;
    }
    return 0;
}

/* Eruption burst strength 0..7 from press recency (wrap-safe, 100 ms steps). */
static int burst_of(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    if (s->now_ms < s->last_press_ms) return 0;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (since >= 1200u) return 0;
    int b = (int)((1200u - since) / 100u);
    return b > 7 ? 7 : b;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int surge = surge_of(now % VOL_CYCLE);

    kso_draw_text_centered(c, 32, 2, "VOLCANO", true);
    /* mountain silhouette, apex (32,30), base y=96 */
    for (int y = 30; y <= 96; y++) {
        int hw = (y - 30) * 30 / 66;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, true);
    }
    /* crater: solid lava pool plus a Bayer-dithered glow halo that flickers
     * on a quantized sine and swells with the surge (HERO beat) */
    kso_fill_rect(c, 26, 29, 12, 5, false);
    kso_fill_circle(c, 32, 31, 3, true);
    int sv = kso_sin32(now / 100u);
    int glow = 8 + sv * 8 / 127 + surge * 3;
    if (glow < 0) glow = 0;
    if (glow > 16) glow = 16;
    int hr = 5 + (surge > 0 ? surge : 0);
    for (int a = 0; a < 16; a++) {
        int hx = 32 + hr * kso_sin32((uint32_t)a * 2u) / 127;
        int hy = 31 + hr * kso_sin32((uint32_t)a * 2u + 8u) / 127;
        px_dither(c, hx, hy, glow);
    }
    /* lava channel down the right slope: quantized flicker, Bayer fade */
    for (int y = 36; y <= 92; y += 2) {
        if (((now / 100u + (uint32_t)y) % 3u) == 0u) continue;
        int x = 32 + (y - 36) / 3
              + (kso_sin32(now / 100u + (uint32_t)y * 3u) * 2) / 127;
        int level = 16 - (y - 36) * 12 / 56;
        px_dither(c, x, y, level);
        px_dither(c, x + 1, y, level);
    }
    /* smoke puffs rising from the crater: ease-out rise, staggered 200 ms
     * apart, fading through Bayer dither as they climb */
    for (int i = 0; i < 3; i++) {
        uint32_t age = (now + (uint32_t)i * 200u) % 600u;
        int t = ease_out((int)(age * 256u / 600u));
        int sy = 28 - (18 * t) / 256;
        int sr = 2 + (int)(age / 200u);
        int sx = 32 + (kso_sin32(now / 500u + (uint32_t)i * 9u) * 3) / 127;
        int level = 16 - (int)(age * 16u / 600u);
        if (sy > 8) ring(c, sx, sy, sr, level);
    }
    /* ground + sparse grass */
    kso_hline(c, 0, 97, 64, true);
    for (int i = 0; i < 4; i++) {
        int gx = 6 + i * 16;
        kso_vline(c, gx, 98, 2 + (i % 2) * 2, true);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int wpm = (int)s->wpm;
    int burst = burst_of(s);
    int surge = surge_of(now % VOL_CYCLE);

    kso_draw_text_centered(c, 32, 2, "ERUPTION", true);
    /* small cone, apex (32,84), base y=112 */
    for (int y = 84; y <= 112; y++) {
        int hw = (y - 84) * 18 / 28;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, true);
    }
    kso_fill_rect(c, 28, 83, 8, 3, false);
    kso_fill_circle(c, 32, 84, 3, true);

    /* ballistic eruption column: true integer parabolas on 100 ms frames,
     * y = 84 - A*t + t^2; height scales with wpm, burst and the surge;
     * particles fade through Bayer dither as they fly */
    for (int i = 0; i < 16; i++) {
        uint32_t n = (uint32_t)i * 748796421u + 31u;
        int vx = (int)(n % 17u) - 8;                            /* -8..8 */
        int A = 10 + (int)((n >> 8) % 8u) + wpm / 12 + burst / 2
              + (surge > 0 ? surge : 0);
        if (A > 18) A = 18;
        int tf = (int)((now / 100u + (uint32_t)i * 3u) % (uint32_t)A);
        int x = 32 + vx * tf / 4;
        int y = 84 - A * tf + tf * tf;
        px_dither(c, x, y, 16 - tf * 16 / A);
    }

    /* press burst: extra wide shower, staggered 100 ms apart (cap 500 ms) */
    if (burst > 0) {
        int B = 4 + burst;                                     /* 5..11 frames */
        for (int j = 0; j < 8; j++) {
            int tf = (int)((now / 100u + (uint32_t)(j % 5)) % (uint32_t)B);
            int dx = (j * 37) % 25 - 12;
            int x = 32 + dx * tf / 4;
            int y = 84 - B * tf + (tf * tf) / 2;
            px_dither(c, x, y, 16 - tf * 16 / B);
        }
    }

    /* slow ash rain on a quantized 200 ms loop (TEXTURE) */
    for (int i = 0; i < 12; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 7u;
        int x = (int)((n >> 24) % 64u);
        int y = (int)((now / 200u + (uint32_t)i * 50u) % 128u);
        kso_px(c, x, y, true);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, burst > 0 ? "BOOM" : "ASH", true);
    kso_draw_text(c, 40, 120, "W", true);
    draw_u32(c, 48, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
