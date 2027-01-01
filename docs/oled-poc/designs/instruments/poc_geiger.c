// Animation: balanced
/*
 * PoC 94 — "Geiger Counter" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: clicks are hash-of-time-bucket events over 200 ms buckets
 * (quantized to the 100 ms frame grid; never rand()) with varying pip
 * heights; CPM counts the clicks in the last 60 s worth of buckets (300
 * buckets). Inspired by TurtleAnimations
 * interactive/keyboard_fireworks.py (input-driven event sparks) and
 * physics/particles.py (short-lived particles).
 *
 * Left:  strip chart of the last 60 buckets — pips scroll with now_ms — plus
 *        a click LED that fades across each clicking bucket.
 * Right: big CPM digits, a shimmering radiation bar, a tick progress line
 *        and seconds since the last click.
 *
 * Motion: easing family = ease-out for the live pip growth; the strip scroll
 *         and tick progress are continuous loops and stay linear per spec.
 *         HERO = live pip + click LED; SUPPORT = strip pips; TEXTURE =
 *         radiation-bar shimmer. Follow-through: the click LED fades through
 *         4x4 Bayer dither across the full 200 ms bucket instead of
 *         snapping off after 60 ms. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the live pip growth; the click LED fades via 4x4 Bayer
 * ordered dithering. All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define BUCKET_MS 200u   /* quantized to the 100 ms frame grid */
#define STRIP_COLS 60
#define CPM_BUCKETS 300  /* 300 x 200 ms = 60 s window */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

/* Pip height: 0 (no click) or 2..10 for bucket b. */
static int bucket_h(int32_t b, uint32_t rate) {
    uint32_t h = hash32((uint32_t)b * 2654435761u ^ 0x85ebca6bu);
    if ((h % 100u) >= rate) return 0;
    return 2 + (int)((h >> 8) % 9u);
}

static uint32_t click_rate(const kso_state_t *s) {
    return 10u + (uint32_t)s->wpm / 6u;   /* click probability in % */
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

/* Scaled-up digits: each font pixel becomes a scale x scale block. */
static void draw_big(kso_canvas_t *c, int cx, int y, const char *t, int scale) {
    int len = 0;
    while (t[len] != '\0') len++;
    int x = cx - (len * 6 * scale - scale) / 2;
    for (int i = 0; i < len; i++) {
        unsigned char u = (unsigned char)t[i];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, true);
                }
            }
        }
        x += 6 * scale;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rate = click_rate(s);
    int32_t base = (int32_t)(s->now_ms / BUCKET_MS);

    kso_draw_text_centered(c, 32, 2, "STRIP", true);
    kso_rect(c, 1, 12, 62, 106, true);
    kso_hline(c, 2, 116, 60, true);
    for (int i = 0; i < STRIP_COLS; i++) {
        int h = bucket_h(base - (STRIP_COLS - 1 - i), rate);
        if (h > 0) kso_fill_rect(c, 2 + i, 116 - h, 1, h, true);
    }
    /* live pip grows through the current bucket with ease-out, so it springs
     * up quickly and settles instead of rising at constant speed */
    if (bucket_h(base, rate) > 0) {
        int grow = ease_out((int)((s->now_ms % BUCKET_MS) * 256u / BUCKET_MS)) * 10 / 256;
        if (grow > 0) kso_fill_rect(c, 62, 116 - grow, 1, grow, true);
    }
    /* click LED at the start of a clicking bucket, fading through Bayer
     * dither across the whole 200 ms bucket (follow-through) */
    uint32_t bp = s->now_ms % BUCKET_MS;
    if (bucket_h(base, rate) > 0) {
        int op = (int)((BUCKET_MS - bp) * 16u / BUCKET_MS);
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy <= 4 && dither_on(57 + dx, 6 + dy, op)) {
                    kso_px(c, 57 + dx, 6 + dy, true);
                }
            }
        }
    }
    kso_draw_text(c, 2, 121, "200MS/B", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t rate = click_rate(s);
    int32_t base = (int32_t)(s->now_ms / BUCKET_MS);

    uint32_t cpm = 0u;
    int32_t last = -1;
    for (int32_t k = 0; k < CPM_BUCKETS; k++) {
        if (bucket_h(base - k, rate) > 0) {
            cpm++;
            if (last < 0) last = k;
        }
    }

    kso_draw_text_centered(c, 32, 2, "CPM", true);
    char n[5];
    n[0] = (char)('0' + (cpm / 1000u) % 10u);
    n[1] = (char)('0' + (cpm / 100u) % 10u);
    n[2] = (char)('0' + (cpm / 10u) % 10u);
    n[3] = (char)('0' + cpm % 10u);
    n[4] = '\0';
    draw_big(c, 32, 14, n, 2);

    /* radiation bar, segments shimmer with time */
    kso_draw_text(c, 2, 44, "RAD", true);
    kso_rect(c, 2, 54, 60, 10, true);
    int len = (int)(cpm * 58u / (uint32_t)CPM_BUCKETS);
    if (len > 58) len = 58;
    uint32_t tick = s->now_ms / 50u;
    for (int x = 0; x < len; x++) {
        if ((hash32((uint32_t)x * 7u + tick) % 3u) != 0u) {
            kso_fill_rect(c, 3 + x, 55, 1, 8, true);
        }
    }

    /* tick progress within the current bucket */
    int prog = (int)((s->now_ms % BUCKET_MS) * 58u / BUCKET_MS);
    kso_hline(c, 3, 72, prog, true);

    kso_draw_text(c, 2, 84, "SINCE", true);
    if (last >= 0) {
        draw_u32(c, 38, 84, (uint32_t)last / 5u);   /* 200 ms buckets -> seconds */
        kso_draw_text(c, 52, 84, "S", true);
    } else {
        kso_draw_text(c, 38, 84, "--", true);
    }

    /* click LED, Bayer-dithered fade across the bucket (follow-through) */
    uint32_t bp = s->now_ms % BUCKET_MS;
    if (bucket_h(base, rate) > 0) {
        int op = (int)((BUCKET_MS - bp) * 16u / BUCKET_MS);
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy <= 4 && dither_on(57 + dx, 100 + dy, op)) {
                    kso_px(c, 57 + dx, 100 + dy, true);
                }
            }
        }
    }
    kso_draw_text_centered(c, 32, 116, "GEIGER", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
