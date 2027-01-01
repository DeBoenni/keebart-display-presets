// Animation: balanced
/*
 * PoC 87 — "Moon Phase" (OLED 64x128, Sofle Choc Pro).
 *
 * A 60 s cycle stands in for the 29.5 d synodic month. The terminator is an
 * offset ellipse drawn in pure integer math: a pixel is lit when
 * s*dx*r >= t*q with q^2 = r^2 - dy^2, compared squared, so no sqrt and no
 * floats. Balanced mode. Inspired by TurtleAnimations
 * legacy/crescent_cardioid.py (crescent geometry) and
 * legacy/orbital_flower_pattern.py (cyclic phase wheel).
 *
 * Left:  48 px moon disc with exact terminator shadow and craters, twinkling
 *        stars, two drifting cloud wisps, horizon hills.
 * Right: phase-name marquee (NEW .. FULL .. WANING), illuminated % in big
 *        digits, day-of-month counter, 8-pip blinking phase wheel, mini moon.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the terminator itself rides the phase cosine — naturally eased,
 *     never linear. The HERO glow is a Bayer-dithered halo around the disc
 *     whose density follows illumination, so it swells smoothly as the moon
 *     fills and dissolves as it wanes (one continuous "wow", no second one).
 *   Layers: HERO = the moon disc + illumination-driven halo; SUPPORT = the
 *     phase wheel (current pip pulses through Bayer dither instead of a
 *     binary hash blink), marquee and counters; TEXTURE = stars
 *     (Bayer-dithered twinkle), drifting wisps, hills.
 *   Restraint: wisp drift and the marquee stay linear (continuous loops /
 *     status text, spec-exempt); telemetry digits are not overshot.
 *   Timing: cycle 60000ms, twinkle 200ms, pip pulse 200ms, wisp scroll
 *     1000ms steps — all multiples of 100ms.
 */
#include "oled_canvas.h"

#define MOON_CYCLE_MS 60000u
#define MOON_R 24

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

static const char *const PHASE_NAME[8] = {
    "NEW MOON", "WAXING CRESCENT", "FIRST QUARTER", "WAXING GIBBOUS",
    "FULL MOON", "WANING GIBBOUS", "LAST QUARTER", "WANING CRESCENT"
};

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

static int scroll_off(uint32_t now_ms, int spd) {
    int mag = spd < 0 ? -spd : spd;
    uint32_t off = (now_ms / 1000u) * (uint32_t)mag + ((now_ms % 1000u) * (uint32_t)mag) / 1000u;
    return spd < 0 ? -(int)off : (int)off;
}

/* 5x7 font scaled 2x, centred on cx. */
static void draw_big2(kso_canvas_t *c, int cx, int y, const char *txt) {
    int n = 0;
    while (txt[n]) n++;
    int total = n * 12 - 2;
    int x0 = cx - total / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)txt[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 12 + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

/* Moon disc of radius r with terminator shadow for phase step p32 (0..31). */
static void moon_disc(kso_canvas_t *c, int cx, int cy, int r, uint32_t p32) {
    int cosv = kso_sin32((p32 + 8u) & 31u);          /* cos(2*pi*p) in -127..127 */
    int t = (r * cosv) / 127;                        /* terminator offset, signed */
    bool waxing = p32 < 16u;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy > r * r) continue;
            int q2 = r * r - dy * dy;
            int a = (waxing ? dx : -dx) * r;
            bool lit;
            if (t >= 0) lit = (a >= 0 && a * a >= t * t * q2);
            else        lit = (a >= 0 || a * a <= t * t * q2);
            kso_px(c, cx + dx, cy + dy, lit);
        }
    }
}

/* Thin 25% checker wisp scrolling across the moon. */
static void wisp(kso_canvas_t *c, uint32_t now, int y0, int spd) {
    int off = scroll_off(now, spd);
    for (int y = y0; y < y0 + 3; y++) {
        for (int x = 0; x < 64; x++) {
            if ((((unsigned)(x + off) ^ (unsigned)y) & 3u) == 0u) kso_px(c, x, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t p32 = (now % MOON_CYCLE_MS) * 32u / MOON_CYCLE_MS;
    int cx = 32, cy = 56, r = MOON_R;
    uint32_t tw = now / 200u;
    int cosv = kso_sin32((p32 + 8u) & 31u);
    int illum = (127 - cosv) * 100 / 254;             /* 0..100 % */

    /* stars, kept out of the moon's bounding box; Bayer-dithered twinkle
     * (density fade) instead of a binary hash drop */
    for (int i = 0; i < 26; i++) {
        int x = (int)(hash32((uint32_t)i * 3u + 11u) & 63u);
        int y = (int)(hash32((uint32_t)i * 5u + 7u) % 100u);
        if (x > cx - r - 2 && x < cx + r + 2 && y > cy - r - 2 && y < cy + r + 2) continue;
        int level = 6 + (int)(hash32((uint32_t)i * 17u + tw) & 7u) * 2;
        if (level > 16) level = 16;
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
        if (level >= 14 && (hash32((uint32_t)i + 99u) & 7u) == 0u) {
            if (bayer_on(x + 1, y, level)) kso_px(c, x + 1, y, true);
            if (bayer_on(x, y + 1, level)) kso_px(c, x, y + 1, true);
        }
    }

    moon_disc(c, cx, cy, r, p32);

    /* HERO glow: a Bayer-dithered halo whose density follows illumination —
     * it swells as the moon fills (the phase cosine is the easing curve)
     * and dissolves as it wanes. */
    if (illum > 60) {
        int level = (illum - 60) * 16 / 40;           /* 0..16 at full */
        for (uint32_t a = 0u; a < 32u; a += 2u) {
            int hx = cx + (r + 4) * kso_sin32(a + 8u) / 127;
            int hy = cy + (r + 4) * kso_sin32(a) / 127;
            if (bayer_on(hx, hy, level)) kso_px(c, hx, hy, true);
        }
    }

    /* craters, punched only where the disc is lit */
    static const int CR[4][2] = { {-8, -6}, {7, 2}, {-3, 10}, {10, -9} };
    for (int i = 0; i < 4; i++) {
        int px = cx + CR[i][0];
        int py = cy + CR[i][1];
        if (kso_get_px(c, px, py)) {
            kso_px(c, px, py, false);
            kso_px(c, px + 1, py, false);
            kso_px(c, px, py + 1, false);
        }
    }

    /* drifting wisps over the moon */
    wisp(c, now, 40, 5);
    wisp(c, now, 68, -8);

    /* horizon + hills */
    kso_hline(c, 0, 108, 64, true);
    kso_line(c, 4, 108, 16, 98, true);
    kso_line(c, 16, 98, 28, 108, true);
    kso_line(c, 40, 108, 52, 100, true);
    kso_line(c, 52, 100, 63, 108, true);
    kso_draw_text(c, 2, 116, "MOON", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t p32 = (now % MOON_CYCLE_MS) * 32u / MOON_CYCLE_MS;
    int idx = (int)(p32 / 4u);
    int cosv = kso_sin32((p32 + 8u) & 31u);
    int illum = (127 - cosv) * 100 / 254;             /* 0..100 % */

    kso_draw_text_centered(c, 32, 4, "MOON PHASE", true);
    kso_draw_marquee_centered(c, 2, 60, 18, PHASE_NAME[idx], now, true);

    char pct[6];
    pct[0] = (char)('0' + illum / 100);
    pct[1] = (char)('0' + (illum / 10) % 10);
    pct[2] = (char)('0' + illum % 10);
    pct[3] = '%';
    pct[4] = '\0';
    draw_big2(c, 32, 34, pct);
    kso_draw_text_centered(c, 32, 54, "ILLUM", true);

    uint32_t day10 = (now % MOON_CYCLE_MS) * 295u / MOON_CYCLE_MS;   /* day*10 */
    char d[8];
    d[0] = (char)('0' + day10 / 100u);
    d[1] = (char)('0' + (day10 / 10u) % 10u);
    d[2] = '.';
    d[3] = (char)('0' + day10 % 10u);
    d[4] = '\0';
    kso_draw_text(c, 2, 66, "DAY", true);
    kso_draw_text(c, 26, 66, d, true);
    kso_draw_text(c, 2, 76, "/29.5D", true);

    /* 8-pip phase wheel; the current pip pulses through Bayer dither
     * (a density fade) instead of a binary hash blink */
    for (int i = 0; i < 8; i++) {
        int x = 4 + i * 7;
        kso_rect(c, x, 94, 5, 9, true);
        if (i == idx) {
            int level = 8 + kso_sin32(now / 200u + (uint32_t)i * 5u) * 8 / 127;
            for (int dy = 1; dy < 8; dy++) {
                for (int dx = 1; dx < 4; dx++) {
                    if (bayer_on(x + dx, 94 + dy, level)) kso_px(c, x + dx, 94 + dy, true);
                }
            }
        }
    }

    /* mini moon showing the same phase */
    moon_disc(c, 32, 116, 8, p32);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
