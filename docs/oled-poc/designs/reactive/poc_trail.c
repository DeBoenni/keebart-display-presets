// Animation: balanced
/*
 * PoC — "Comet Trail" (OLED 64x128, Sofle Choc Pro).
 *
 * Typing-reactive comet trail. Balanced mode: ~10 fps while typing (the trail
 * fades over ~2.4 s after each press), throttles when idle, wakes on press.
 *
 * The ABI only exposes ONE last_press_ms, so older presses are reconstructed
 * deterministically: at wpm W the average inter-press interval is
 * 60000/(5*W) ms, so press #(total-1-i) is assumed to have happened at
 * last_press_ms - i*interval. Each press index maps to a fixed pseudo-random
 * screen position hash(press_index). The newest press is the comet head
 * (with the last-key glyph bouncing on top); older presses are fading dots.
 *
 * Left:  comet trail scene + layer pill + "TRAIL" label.
 * Right: big 3x/4x last-key glyph that pops right after a press, with a mini
 *        comet orbiting it and a blinking WPM cursor (both fast functions of
 *        now_ms, so the half animates within 300 ms) + WPM, key counters and
 *        the decaying energy bar.
 *
 * Pure function of now_ms / last_press_ms / wpm / press counters — reproducible
 * previews, no static state, no floats, no heap.
 *
 * Motion: HERO = the comet head + last-key glyph. SUPPORT = trail dots,
 *   telemetry, energy bar. TEXTURE = the orbiting mini comet and cursor
 *   blink (ambient loops).
 *   Easing: the head-glyph bounce and the energy recency bonus decay on
 *   ease-out curves (fast hit, gentle settle) instead of linear ramps.
 *   Anticipation + follow-through: on each press the hero glyph crouches to
 *   2x for 100 ms, overshoots to 4x for 100 ms, then settles at 3x.
 *   Bayer dithering: the comet halo fades by density over 500 ms, tail
 *   pixels fade along the tail, and older press dots fade by density over
 *   their whole life instead of binary age thresholds.
 *   Stagger: energy-bar segments react 100 ms apart (capped at 500 ms).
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

#define TRAIL_N    14       /* max presses shown in the trail */
#define TRAIL_LIFE 2400u    /* ms a press stays visible */

/* ---------- deterministic integer helpers ---------- */

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

/* ms since last press; 0xFFFFFFFFu when unknown (never pressed / clock skew) */
static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
}

/* ms per key at the current wpm (5 keys per word), clamped to a sane range */
static uint32_t press_interval(const kso_state_t *s) {
    uint32_t kpm = (uint32_t)s->wpm * 5u;
    if (kpm < 30u) return 2000u;
    uint32_t iv = 60000u / kpm;
    if (iv < 80u) iv = 80u;
    if (iv > 2000u) iv = 2000u;
    return iv;
}

/* typing energy 0..10: wpm plus a recency bonus that decays while idle.
 * `delay_ms` staggers the reaction (used per bar segment, 100 ms steps). */
static int energy_of(const kso_state_t *s, uint32_t delay_ms) {
    int e = (int)s->wpm / 12;
    uint32_t since = since_press(s);
    if (since != 0xFFFFFFFFu && since >= delay_ms) {
        uint32_t t = since - delay_ms;
        if (t < 3000u) e += (int)((3000u - t) / 500u);   /* +0..6 */
    }
    if (e > 10) e = 10;
    return e;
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

/* 10-segment energy bar. Segments react with a 100 ms stagger each (capped
 * at 500 ms) so the bar fills as a wave; the frontier segment is
 * Bayer-softened for a soft leading edge. */
static void energy_bar(kso_canvas_t *c, const kso_state_t *s, int y) {
    for (int i = 0; i < 10; i++) {
        uint32_t delay = (uint32_t)(i < 5 ? i : 5) * 100u;
        int e = energy_of(s, delay);
        if (i < e) {
            kso_fill_rect(c, 2 + i * 6, y, 5, 5, true);
        } else {
            kso_rect(c, 2 + i * 6, y, 5, 5, true);
            if (i == e) {
                for (int j = 0; j < 5; j++) {
                    for (int k = 0; k < 5; k++) {
                        if (dither_on(2 + i * 6 + k, y + j, 8)) {
                            kso_px(c, 2 + i * 6 + k, y + j, true);
                        }
                    }
                }
            }
        }
    }
    kso_hline(c, 2, y + 6, 60, true);
}

/* ---------- comet trail ---------- */

/* press i steps back from the newest press -> (x, y) in [4..59] x [y0..y1) */
static void press_pos(uint32_t idx, int y0, int y1, int *x, int *y) {
    uint32_t h = hash32(idx * 2654435761u + 11u);
    *x = 4 + (int)(h % 56u);
    *y = y0 + (int)((h >> 8) % (uint32_t)(y1 - y0));
}

static void trail_field(kso_canvas_t *c, const kso_state_t *s, int y0, int y1) {
    uint32_t since = since_press(s);
    if (since == 0xFFFFFFFFu || since >= TRAIL_LIFE) return;
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t iv = press_interval(s);
    for (int i = 0; i < TRAIL_N; i++) {
        uint32_t back = (uint32_t)i * iv;
        if (back > s->last_press_ms) break;          /* would predate boot */
        uint32_t age = since + back;
        if (age >= TRAIL_LIFE) break;
        uint32_t idx = total >= (uint32_t)i + 1u ? total - 1u - (uint32_t)i : 0u;
        int x, y;
        press_pos(idx, y0, y1, &x, &y);
        if (i == 0) {
            /* comet head: solid core + Bayer-dithered halo fading over
             * 500 ms (density fade, not a binary radius step) */
            kso_fill_circle(c, x, y, 1, true);
            if (age < 500u) {
                int level = 16 - (int)(age * 16u / 500u);
                for (int dy = -2; dy <= 2; dy++) {
                    for (int dx = -2; dx <= 2; dx++) {
                        int d2 = dx * dx + dy * dy;
                        if (d2 <= 4 && d2 > 1 && dither_on(x + dx, y + dy, level)) {
                            kso_px(c, x + dx, y + dy, true);
                        }
                    }
                }
            }
            /* tail: 3 pixels back along the motion vector, fading by Bayer
             * density along the tail (follow-through) */
            if (age < 1200u) {
                int px, py;
                press_pos(idx + 1u, y0, y1, &px, &py);
                int dx = x - px, dy = y - py;
                for (int j = 1; j <= 3; j++) {
                    int level = 14 - j * 4;      /* 10, 6, 2 */
                    int tx = x - dx * j / 4, ty = y - dy * j / 4;
                    if (dither_on(tx, ty, level)) kso_px(c, tx, ty, true);
                }
            }
            /* bouncing last-key glyph on the head; the bounce decays on an
             * ease-out curve (fast hit, gentle settle) over 600 ms */
            int amp = 0;
            if (age < 600u) {
                amp = (256 - ease_out((int)(age * 256u / 600u))) * 6 / 256;
            }
            int bounce = (kso_sin32(s->now_ms / 100u) * amp) / 127;
            char ch = s->last_key[0] ? s->last_key[0] : '-';
            int gx = x - 3; if (gx < 2) gx = 2;  if (gx > 57) gx = 57;
            int gy = y - 3 + bounce; if (gy < 20) gy = 20; if (gy > 110) gy = 110;
            kso_draw_char(c, gx, gy, ch, true);
        } else {
            /* older presses: dots fading by Bayer density over their whole
             * life (follow-through ghosts instead of binary cutoffs) */
            int level = (int)((TRAIL_LIFE - age) * 16u / TRAIL_LIFE);
            if (dither_on(x, y, level)) kso_px(c, x, y, true);
            if (age < 900u) {
                int level2 = level / 2;
                if (dither_on(x + 1, y, level2)) kso_px(c, x + 1, y, true);
                if (dither_on(x, y + 1, level2)) kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* ---------- right half: hero glyph + telemetry ---------- */

/* 5x7 font drawn scale x scale (integer only), centered at (cx, cy). */
static void draw_text_scaled(kso_canvas_t *c, int cx, int cy, const char *text, int scale) {
    int len = (int)strlen(text);
    if (len == 0 || scale < 1) return;
    int w = len * 6 * scale - scale;
    int x0 = cx - w / 2, y0 = cy - (7 * scale) / 2;
    for (const char *p = text; *p; p++) {
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + (int)(p - text) * 6 * scale + col * scale,
                                  y0 + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_fill_round_rect(c, 2, 3, 60, 15, 4, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 7, lname, false);

    trail_field(c, s, 26, 104);

    kso_draw_text_centered(c, 32, 118, "TRAIL", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 2, "WPM", true);
    kso_draw_text(c, 26, 2, n, true);
    /* blinking block cursor after the WPM digits: period 200 ms, so every
     * 300 ms window flips it (now/100 advances exactly 3 steps per 300 ms) */
    if (((s->now_ms / 100u) & 1u) != 0u) kso_fill_rect(c, 50, 2, 5, 7, true);
    kso_hline(c, 2, 12, 60, true);

    /* hero last-key glyph press pop: 100 ms anticipation crouch (2x),
     * 100 ms overshoot (4x), then settle at 3x (follow-through) */
    uint32_t since = since_press(s);
    int scale = 3;
    if (since < 100u) scale = 2;
    else if (since < 200u) scale = 4;
    const char *key = s->last_key[0] ? s->last_key : "-";
    while (scale > 1 && (int)strlen(key) * 6 * scale - scale > 62) scale--;
    draw_text_scaled(c, 32, 58, key, scale);

    /* mini comet orbiting the hero glyph with a 2-dot fading tail;
     * phase advances 10 of 32 steps per 300 ms */
    uint32_t ph = s->now_ms / 30u;
    kso_fill_circle(c, 32 + (kso_sin32(ph) * 27) / 127,
                       58 - (kso_sin32(ph + 8u) * 27) / 127, 1, true);
    kso_px(c, 32 + (kso_sin32(ph - 3u) * 27) / 127,
              58 - (kso_sin32(ph + 5u) * 27) / 127, true);
    kso_px(c, 32 + (kso_sin32(ph - 6u) * 27) / 127,
              58 - (kso_sin32(ph + 2u) * 27) / 127, true);

    kso_hline(c, 2, 88, 60, true);
    kso_draw_text(c, 2, 94, "KEYS", true);
    draw_u32(c, 32, 94, s->left_presses + s->right_presses);
    kso_draw_text(c, 2, 106, "L", true);
    draw_u32(c, 10, 106, s->left_presses);
    kso_draw_text(c, 34, 106, "R", true);
    draw_u32(c, 42, 106, s->right_presses);

    energy_bar(c, s, 118);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
