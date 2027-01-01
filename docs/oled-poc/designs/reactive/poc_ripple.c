// Animation: balanced
/*
 * PoC — "Ripple" (OLED 64x128, Sofle Choc Pro).
 *
 * Typing-reactive impact rings. Balanced mode: ~10 fps while typing (rings
 * animate for ~1.6 s after each press), throttles when idle, sleeps after
 * 60 s and wakes on the next keypress.
 *
 * Left:  expanding ripple rings from screen center + impact splash on each
 *        press, layer pill, last-key chip, decaying energy bar.
 * Right: mini 6x5 keymap with the last-pressed key highlighted; the ripple
 *        originates at that key's position (derived deterministically from
 *        the press counters + last_key string), plus WPM / key counters.
 *
 * Both halves: a hard WPM burst (wpm >= 60 within 300 ms of a press) shakes
 * the whole framebuffer by a decaying +/-3 px offset (game-juice screen shake).
 *
 * Everything is a pure function of now_ms - last_press_ms and wpm, so
 * previews are reproducible. No static state, no floats, no heap.
 *
 * Motion: HERO = the expanding ripple rings. SUPPORT = impact splash,
 *   layer pill, last-key chip, energy bar. TEXTURE = the idle origin dot
 *   and the keymap grid.
 *   Easing: ring radius runs ease-out over the ripple life (fast burst,
 *   decelerating drift) instead of linear growth.
 *   Anticipation: the origin dot contracts 3 -> 1 px during the first
 *   100 ms after a press, before the ring bursts out.
 *   Follow-through: trailing echo rings fade by Bayer density and outlive
 *   the leading edge; the hot-key highlight fades in over 100 ms after the
 *   ripple originates from it.
 *   Stagger: energy-bar segments react 100 ms apart (capped at 500 ms), so
 *   the bar fills as a wave; the frontier segment is Bayer-softened.
 *   The wpm>=60 screen shake stays as the one "wow" moment, now quantized
 *   to 100 ms steps. All durations are multiples of 100 ms.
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

#define RIPPLE_LIFE 1600u   /* ms a ripple stays visible */

/* ---------- deterministic integer helpers ---------- */

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

static uint32_t str_hash(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

/* ms since last press; 0xFFFFFFFFu when unknown (never pressed / clock skew) */
static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
}

/* typing energy 0..10: wpm plus a recency bonus that decays while idle.
 * `delay_ms` staggers the reaction: a segment with a delay has not reacted
 * yet while since < delay, then decays from the moment its delay elapses. */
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

/* ---------- drawing ---------- */

/* Midpoint-circle outline; every pixel is gated through the Bayer matrix at
 * `level` (0..16) so rings fade by density instead of binary on/off. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int level) {
    if (r < 0) return;
    if (r == 0) {
        if (dither_on(cx, cy, level)) kso_px(c, cx, cy, true);
        return;
    }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        if (dither_on(cx + x, cy + y, level)) kso_px(c, cx + x, cy + y, true);
        if (dither_on(cx + y, cy + x, level)) kso_px(c, cx + y, cy + x, true);
        if (dither_on(cx - y, cy + x, level)) kso_px(c, cx - y, cy + x, true);
        if (dither_on(cx - x, cy + y, level)) kso_px(c, cx - x, cy + y, true);
        if (dither_on(cx - x, cy - y, level)) kso_px(c, cx - x, cy - y, true);
        if (dither_on(cx - y, cy - x, level)) kso_px(c, cx - y, cy - x, true);
        if (dither_on(cx + y, cy - x, level)) kso_px(c, cx + y, cy - x, true);
        if (dither_on(cx + x, cy - y, level)) kso_px(c, cx + x, cy - y, true);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Expanding ripple: radius eases out over the ripple's life (fast burst,
 * decelerating drift — physical for a water ripple); max radius grows with
 * wpm. Anticipation: the origin dot contracts during the first 100 ms before
 * the ring bursts out. Follow-through: trailing echo rings fade by Bayer
 * density and outlive the leading edge. */
static void ripple(kso_canvas_t *c, const kso_state_t *s, int cx, int cy) {
    uint32_t since = since_press(s);
    if (since == 0xFFFFFFFFu || since > RIPPLE_LIFE) {
        kso_px(c, cx, cy, true);                     /* idle: just the origin dot */
        return;
    }
    int max_r = 24 + (int)s->wpm / 2;                /* px over the full life */
    if (max_r > 100) max_r = 100;
    int eased = ease_out((int)(since * 256u / RIPPLE_LIFE));
    int r = eased * max_r / 256;
    if (r >= 1) {
        /* leading edge stays dense longest; echoes fade faster */
        int life_left = (int)((RIPPLE_LIFE - since) * 16u / RIPPLE_LIFE);
        ring(c, cx, cy, r, 8 + life_left / 2);
        ring(c, cx, cy, r - 4, 4 + life_left / 4);
        ring(c, cx, cy, r - 8, 2 + life_left / 8);
    }
    if (since < 100u) {
        /* anticipation: the origin dot contracts 3 -> 1 px before the burst */
        kso_fill_circle(c, cx, cy, 3 - (int)(since * 2u / 100u), true);
    } else if (since < 300u) {
        /* impact splash, fading out by density over 200 ms */
        int level = (int)((300u - since) * 16u / 200u);
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                if (dx * dx + dy * dy <= 4 && dither_on(cx + dx, cy + dy, level)) {
                    kso_px(c, cx + dx, cy + dy, true);
                }
            }
        }
    }
}

/* 10-segment energy bar along the bottom. Segments react with a 100 ms
 * stagger each (capped at 500 ms) so the bar fills as a wave, and the
 * frontier segment is Bayer-softened for a soft leading edge. */
static void energy_bar(kso_canvas_t *c, const kso_state_t *s, int y) {
    for (int i = 0; i < 10; i++) {
        uint32_t delay = (uint32_t)(i < 5 ? i : 5) * 100u;
        int e = energy_of(s, delay);
        if (i < e) {
            kso_fill_rect(c, 2 + i * 6, y, 5, 5, true);
        } else {
            kso_rect(c, 2 + i * 6, y, 5, 5, true);
            if (i == e) {   /* frontier: Bayer-softened half fill */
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

/* Shift the whole framebuffer by (dx, dy) — screen shake. Page layout makes
 * this cheap: horizontal = byte move within a page row, vertical = bit move
 * across pages of the same column. */
static void fb_shift(kso_canvas_t *c, int dx, int dy) {
    if (dx != 0) {
        for (int p = 0; p < (int)KSO_PAGES; p++) {
            uint8_t *row = c->fb + (unsigned)p * KSO_WIDTH;
            if (dx > 0) {
                for (int x = (int)KSO_WIDTH - 1; x >= 0; x--)
                    row[x] = (x - dx >= 0) ? row[x - dx] : 0;
            } else {
                for (int x = 0; x < (int)KSO_WIDTH; x++)
                    row[x] = (x - dx < (int)KSO_WIDTH) ? row[x - dx] : 0;
            }
        }
    }
    if (dy != 0) {
        int adv = dy / 8, r = dy % 8;                /* new[y] = old[y + dy] */
        if (r < 0) { r += 8; adv -= 1; }
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            if (dy > 0) {
                for (int p = 0; p < (int)KSO_PAGES; p++) {
                    uint8_t lo = (p + adv >= 0 && p + adv < (int)KSO_PAGES)
                                 ? c->fb[(unsigned)(p + adv) * KSO_WIDTH + (unsigned)x] : 0;
                    uint8_t hi = (p + adv + 1 >= 0 && p + adv + 1 < (int)KSO_PAGES)
                                 ? c->fb[(unsigned)(p + adv + 1) * KSO_WIDTH + (unsigned)x] : 0;
                    c->fb[(unsigned)p * KSO_WIDTH + (unsigned)x] =
                        r ? (uint8_t)((lo >> r) | (hi << (8 - r))) : lo;
                }
            } else {
                for (int p = (int)KSO_PAGES - 1; p >= 0; p--) {
                    uint8_t lo = (p + adv >= 0 && p + adv < (int)KSO_PAGES)
                                 ? c->fb[(unsigned)(p + adv) * KSO_WIDTH + (unsigned)x] : 0;
                    uint8_t hi = (p + adv + 1 >= 0 && p + adv + 1 < (int)KSO_PAGES)
                                 ? c->fb[(unsigned)(p + adv + 1) * KSO_WIDTH + (unsigned)x] : 0;
                    c->fb[(unsigned)p * KSO_WIDTH + (unsigned)x] =
                        r ? (uint8_t)((lo >> r) | (hi << (8 - r))) : lo;
                }
            }
        }
    }
}

/* Hard wpm burst right after a press: decaying random +/-3 px shake. */
static void apply_shake(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = since_press(s);
    if (since == 0xFFFFFFFFu || s->wpm < 60u || since >= 300u) return;
    int amp = (int)((300u - since) / 100u);         /* 3..0, decaying, 100 ms steps */
    if (amp > 3) amp = 3;
    uint32_t h = hash32((s->now_ms / 100u) * 2654435761u + s->left_presses + s->right_presses);
    int dx = (int)(h % (uint32_t)(2 * amp + 1)) - amp;
    int dy = (int)((h >> 8) % (uint32_t)(2 * amp + 1)) - amp;
    fb_shift(c, dx, dy);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    ripple(c, s, 32, 64);                            /* scene first, UI on top */

    kso_fill_round_rect(c, 2, 3, 60, 15, 4, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 7, lname, false);

    kso_rect(c, 2, 102, 60, 16, true);
    if (s->last_key[0]) kso_draw_text_centered(c, 32, 107, s->last_key, true);
    else kso_draw_text_centered(c, 32, 107, "READY", true);

    energy_bar(c, s, 121);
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

    /* mini 6x5 keymap; the last-pressed key is picked deterministically
     * from the press counters + last_key string (we get no matrix position) */
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t h = hash32(total ^ str_hash(s->last_key));
    int lc = (int)(h % 6u), lr = (int)((h / 6u) % 5u);
    int gx = 2, gy = 16, kw = 10, kh = 12;
    for (int r = 0; r < 5; r++) {
        for (int col = 0; col < 6; col++) {
            kso_rect(c, gx + col * kw, gy + r * kh, 8, 10, true);
        }
    }
    /* ripple from the last key's position, then re-mark the hot key on top;
     * the highlight fades in by Bayer density over 100 ms (follow-through
     * after the ripple originates from the key) */
    ripple(c, s, gx + lc * kw + 4, gy + lr * kh + 5);
    uint32_t key_since = since_press(s);
    int key_level = (key_since == 0xFFFFFFFFu || key_since >= 100u)
                    ? 16 : (int)(key_since * 16u / 100u) + 1;
    for (int j = 0; j < 10; j++) {
        for (int i = 0; i < 8; i++) {
            if (dither_on(gx + lc * kw + i, gy + lr * kh + j, key_level)) {
                kso_px(c, gx + lc * kw + i, gy + lr * kh + j, true);
            }
        }
    }
    kso_draw_char(c, gx + lc * kw + 2, gy + lr * kh + 2,
                  s->last_key[0] ? s->last_key[0] : '?', false);

    kso_hline(c, 2, 80, 60, true);
    kso_draw_text(c, 2, 86, "KEYS", true);
    draw_u32(c, 32, 86, total);
    kso_draw_text(c, 2, 98, "L", true);
    draw_u32(c, 10, 98, s->left_presses);
    kso_draw_text(c, 34, 98, "R", true);
    draw_u32(c, 42, 98, s->right_presses);
    kso_draw_text(c, 2, 110, "KEY", true);
    if (s->last_key[0]) kso_draw_text(c, 26, 110, s->last_key, true);
    else kso_draw_text(c, 26, 110, "-", true);

    energy_bar(c, s, 121);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
    apply_shake(c, s);
}
