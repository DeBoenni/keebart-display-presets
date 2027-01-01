// Animation: balanced
/*
 * PoC 66 — "Fountain" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Several particle streams launch from the bottom center and
 * fly ballistic under gravity, fading with age. Every particle is a pure
 * function of now_ms: launch angle and speed come from a hash of its index,
 * age = now_ms mod period — no simulation state. Inspired by
 * TurtleAnimations physics/engine.py (neon particle fountain: particles
 * spawned at the bottom with an upward velocity plus gravity).
 *
 * Left:  five dotted streams arcing up from a nozzle, dimming with age.
 * Right: stream count plus a max-height bar driven by WPM.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all durations are multiples of
 *   100 ms and all motion is quantized to 100 ms frames.
 *   HERO    — one crown droplet per 2600 ms cycle: 100 ms anticipation (the
 *             nozzle crouches 1 px), then a high ballistic arc (true parabola,
 *             apex ~78 px) drawn solid, followed by a 3-step Bayer-dithered
 *             ghost trail that settles over 300 ms (follow-through), and a
 *             200 ms ease-out nozzle recoil after launch.
 *   SUPPORT — five streams staggered 100 ms apart; particles fly parabolic
 *             arcs and fade with age through 4x4 Bayer dither instead of
 *             binary on/off steps.
 *   TEXTURE — ground line plus faint dithered mist twinkling above the nozzle.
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

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define FO_STREAMS 5
#define FO_PER_STREAM 12
#define FO_PERIOD 2600u   /* ms per cycle (26 frames at 10 fps) */
#define FO_G 200          /* gravity: 1/256 px per frame^2, already halved */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}

/* Ballistic position in 1/256 px; f = age in 100 ms frames.
 * y = y0 + vy*f + g*f^2/2 — a true parabolic arc, not a triangle wave. */
static int fo_x(int vx, int f) { return 32 * 256 + vx * f; }
static int fo_y(int vy, int f) { return 122 * 256 + vy * f + FO_G * f * f; }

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

static void render_fountain(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t cyc = now % FO_PERIOD;
    uint32_t cycle = now / FO_PERIOD;

    /* TEXTURE: faint mist twinkling above the nozzle (Bayer dither) */
    for (int i = 0; i < 6; i++) {
        int mx = 24 + i * 3;
        int my = 112 - (i % 3) * 4;
        int level = 6 + (kso_sin32(now / 200u + (uint32_t)i * 5u) * 6) / 127;
        px_dither(c, mx, my, level);
    }

    /* SUPPORT: five streams, staggered 100 ms apart, Bayer age-fade */
    for (int sidx = 0; sidx < FO_STREAMS; sidx++) {
        uint32_t h = hash32((uint32_t)sidx * 733u + 31u);
        uint32_t ph = ((h & 7u) + 28u) & 31u;        /* fan around straight up */
        int vy = -(2400 + (int)((h >> 8) % 1600u));  /* 1/256 px per frame */
        int vx = (kso_sin32(ph) * 400) / 127;
        /* deliberate stagger: stream i starts 100 ms after stream i-1 */
        uint32_t off = ((uint32_t)sidx * 100u + ((h >> 16) % 21u) * 100u) % FO_PERIOD;
        for (int j = 0; j < FO_PER_STREAM; j++) {
            uint32_t age = (now + off + (uint32_t)j * 200u) % FO_PERIOD;
            int f = (int)(age / 100u);
            uint32_t hv = hash32((uint32_t)sidx * 131u + (uint32_t)j * 17u + 5u);
            int pvx = vx + (int)(hv % 5u) * 40 - 80;
            int px = fo_x(pvx, f) >> 8;
            int py = fo_y(vy, f) >> 8;
            if (py > 122) continue;                  /* landed: absorbed */
            /* fade with age via Bayer dither (was binary size steps) */
            int level = 16 - (int)(age * 16u / FO_PERIOD);
            if (age < 1000u) {
                px_dither(c, px, py, level);
                px_dither(c, px + 1, py, level);
                px_dither(c, px, py + 1, level);
                px_dither(c, px + 1, py + 1, level);
            } else {
                px_dither(c, px, py, level);
            }
        }
    }

    /* HERO: one crown droplet per cycle on a high parabolic arc */
    if (cyc <= 2000u) {
        int hvx = (kso_sin32(cycle * 7u) * 200) / 127;
        int hf = (int)(cyc / 100u);
        /* follow-through: 3 ghost positions settling behind the droplet */
        for (int k = 3; k >= 1; k--) {
            int gf = hf - k;
            if (gf < 0) continue;
            int gx = fo_x(hvx, gf) >> 8;
            int gy = fo_y(-4000, gf) >> 8;
            if (gy > 122) continue;
            px_dither(c, gx, gy, 14 - 4 * k);
        }
        int hx = fo_x(hvx, hf) >> 8;
        int hy = fo_y(-4000, hf) >> 8;
        if (hy <= 122) kso_fill_rect(c, hx, hy, 2, 2, true);
    }

    /* Nozzle: 100 ms anticipation crouch before launch, then a 200 ms
     * ease-out recoil (follow-through) after the droplet leaves. */
    int nx = 29, ny = 122, nw = 7, nh = 5;
    if (cyc >= 2500u) {                 /* anticipation frame */
        nx = 30; ny = 123; nw = 5; nh = 4;
    } else if (cyc < 100u) {            /* recoil stretch */
        ny = 121; nh = 6;
    } else if (cyc < 300u) {            /* recoil settles, ease-out */
        int t = ease_out((int)((cyc - 100u) * 256u / 200u));
        nh = 6 - t / 256;
        ny = 122 - (nh - 5);
    }
    kso_fill_rect(c, nx, ny, nw, nh, true);
    kso_hline(c, 0, 127, 64, true);          /* ground */
    kso_draw_text_centered(c, 32, 2, "FOUNTAIN", true);
}

static void render_stats(kso_canvas_t *c, const kso_state_t *s) {
    int maxh = 16 + (int)s->wpm;             /* px of max jet height */
    if (maxh > 100) maxh = 100;

    kso_draw_text_centered(c, 32, 2, "FOUNTAIN", true);

    /* max-height gauge: frame y 16..119, fill from bottom with a soft
     * Bayer-dithered surface row instead of a hard binary edge */
    kso_rect(c, 8, 16, 12, 104, true);
    kso_fill_rect(c, 10, 118 - maxh + 1, 8, maxh - 1, true);
    for (int x = 10; x < 18; x++) px_dither(c, x, 118 - maxh, 12);

    /* dark bubbles rising inside the filled bar: staggered 200 ms apart,
     * ease-out rise (decelerating), quantized to 100 ms frames */
    for (int i = 0; i < 5; i++) {
        uint32_t p = (s->now_ms + (uint32_t)i * 200u) % 1000u;
        int t = ease_out((int)(p * 256u / 1000u));
        int sy = 118 - (t * 100) / 256;
        int sx = 11 + (int)(hash32(p / 100u + (uint32_t)i * 7u) % 6u);
        kso_px(c, sx, sy, false);
        kso_px(c, sx + 1, sy, false);
    }

    kso_draw_text(c, 26, 20, "MAXH", true);
    draw_u32(c, 26, 30, (uint32_t)maxh);
    kso_draw_text(c, 26, 48, "STRM", true);
    draw_u32(c, 26, 58, FO_STREAMS);
    kso_draw_text(c, 2, 108, "WPM", true);
    draw_u32(c, 30, 108, (uint32_t)s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_fountain(c, s);
    else render_stats(c, s);
}
