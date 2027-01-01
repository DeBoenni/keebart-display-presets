// Animation: always
/*
 * PoC 85 — "Ghosts" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a self-playing arcade loop. Four ghost sprites (dome +
 * wavy skirt + carved eyes) patrol a corridor of pellets: each ghost
 * ping-pongs horizontally on its own hash-seeded period, bobs on a sine,
 * and switches lane at hashed time buckets. Left shows the action; right
 * shows pellets remaining (a cycle driven by now_ms), the score and a
 * scrolling GHOST RUN marquee.
 *
 * Left:  corridor borders, 6x8 twinkling pellet grid, four wandering ghosts.
 * Right: GHOST RUN marquee, PELLETS remaining as big digits, SCORE, WPM,
 *        and a remaining-pellets bar.
 *
 * Inspired by TurtleAnimations physics/particles.py + physics/engine.py
 * (autonomous wandering agents with per-agent hashed behaviour).
 *
 * Motion: ease-in-out ping-pong patrols (decelerate into each edge — the
 *   turnaround anticipates itself) and ease-out lane changes over 100 ms,
 *   staggered 100 ms per ghost. Hero = the four ghosts, support = pellet
 *   field with Bayer-dithered twinkle, texture = corridor. Follow-through:
 *   a dithered after-image lingers 100 ms on the old lane after a switch.
 *   All durations multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (lane changes, settles). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; symmetric ease (ping-pong patrols). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256 + 8));   /* cos: 127 -> -127 */
    return 128 - (c * 128) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define PEL_COLS 6
#define PEL_ROWS 8
#define PEL_TOTAL (PEL_COLS * PEL_ROWS)

/* Ghost sprite, 11x12, row-major MSB-first: dome, body, wavy skirt. */
static const uint8_t GHOST[24] = {
    0x1C, 0x00,  0x7E, 0x80,  0xFE, 0xC0,  0xFF, 0xE0,  0xFF, 0xE0,
    0xFF, 0xE0,  0xFF, 0xE0,  0xFF, 0xE0,  0xFF, 0xE0,  0xFF, 0xE0,
    0xAA, 0xA0,  0x55, 0x40
};

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    return n ^ (n >> 16);
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static void draw_big3(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* corridor borders */
    kso_hline(c, 0, 12, 64, true);
    kso_hline(c, 0, 122, 64, true);

    /* twinkling pellet field */
    for (uint32_t i = 0; i < PEL_TOTAL; i++) {
        uint32_t h = hash32(i * 3u + 1u);
        int px = 6 + (int)(i % PEL_COLS) * 10;
        int py = 20 + (int)(i / PEL_COLS) * 12;       /* 20..104 */
        /* Bayer-dithered twinkle: density breathes on a slow sine (texture) */
        int lvl = 8 + kso_sin32(t / 300u + (h & 31u)) * 8 / 127;
        if (lvl > 4) {
            dither_px(c, px, py, lvl);
            if ((h >> 9) & 1u) {
                dither_px(c, px + 1, py, lvl);
                dither_px(c, px, py + 1, lvl);
            }
        }
    }

    /* four ghosts: eased ping-pong patrols, eased lane changes staggered
       100 ms per ghost, dithered after-image as follow-through */
    for (uint32_t g = 0; g < 4u; g++) {
        uint32_t h = hash32(g * 37u + 11u);
        uint32_t period = 2200u + (h & 7u) * 100u;     /* 2200..2900 ms, quantized */
        uint32_t ph = t % period;
        uint32_t half = period / 2u;
        /* ease_in_out per leg: decelerate into each edge (self-anticipating turn) */
        int e = (ph < half) ? ease_in_out((int)(ph * 256u / half))
                            : ease_in_out((int)((period - ph) * 256u / half));
        int gx = 4 + 48 * e / 256;
        uint32_t lt = t + g * 100u;                    /* staggered lane clock */
        uint32_t lb = lt / 900u;
        uint32_t age = lt % 900u;
        int lane = 26 + (int)(hash32(lb * 4u + g * 13u + 1u) % 4u) * 24;   /* 26..98 */
        int prev_lane = 26 + (int)(hash32((lb - 1u) * 4u + g * 13u + 1u) % 4u) * 24;
        int ly = lane;
        if (age < 100u)
            ly = prev_lane + (lane - prev_lane) * ease_out((int)(age * 256u / 100u)) / 256;
        int gy = ly + kso_sin32(t / 300u + g * 7u) * 3 / 127;
        if (age < 100u && prev_lane != lane) {
            /* follow-through: after-image fades on the old lane for 100 ms */
            int alvl = 16 - (int)(age * 16u / 100u);
            dither_px(c, gx + 5, prev_lane + 5, alvl);
            dither_px(c, gx + 5, prev_lane + 6, alvl);
        }
        kso_blit_mask(c, gx, gy, 11, 12, GHOST, true);
        kso_fill_rect(c, gx + 3, gy + 4, 2, 3, false);   /* eyes */
        kso_fill_rect(c, gx + 6, gy + 4, 2, 3, false);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = s->left_presses + s->right_presses;
    if (total < s->left_presses) total = 0xFFFFFFFFu;
    uint32_t eaten = (t / 250u) % (PEL_TOTAL + 1u);   /* 0..48 */
    uint32_t remain = PEL_TOTAL - eaten;
    uint32_t score = total > 100000u ? 999999u : total * 10u + eaten;

    /* GHOST RUN is 53px wide, scrolls in a 50px window */
    kso_draw_marquee_centered(c, 7, 50, 6, "GHOST RUN", t, true);
    kso_draw_text(c, 4, 24, "PELLETS", true);
    draw_big3(c, 32, 36, remain);
    kso_draw_text(c, 4, 66, "SCORE", true);
    draw_u32(c, 4, 78, score);
    kso_rect(c, 4, 96, 56, 10, true);
    kso_fill_rect(c, 6, 98, (int)(remain * 52u / PEL_TOTAL), 6, true);
    kso_draw_text(c, 4, 114, "WPM", true);
    draw_u32(c, 34, 114, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
