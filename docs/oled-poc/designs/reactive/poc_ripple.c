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
 */
#include "oled_canvas.h"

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

/* typing energy 0..10: wpm plus a recency bonus that decays while idle */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;
    uint32_t since = since_press(s);
    if (since < 3000u) e += (int)((3000u - since) / 500u);   /* +0..6 */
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

/* Midpoint-circle outline; step > 1 plots every step-th point (dither fade). */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int step) {
    if (r < 0) return;
    if (r == 0) { kso_px(c, cx, cy, true); return; }
    if (step < 1) step = 1;
    int x = r, y = 0, err = 1 - r, n = 0;
    while (x >= y) {
        if ((n++ % step) == 0) {
            kso_px(c, cx + x, cy + y, true); kso_px(c, cx + y, cy + x, true);
            kso_px(c, cx - y, cy + x, true); kso_px(c, cx - x, cy + y, true);
            kso_px(c, cx - x, cy - y, true); kso_px(c, cx - y, cy - x, true);
            kso_px(c, cx + y, cy - x, true); kso_px(c, cx + x, cy - y, true);
        }
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

/* Expanding ripple: radius grows with press age, speed grows with wpm. */
static void ripple(kso_canvas_t *c, const kso_state_t *s, int cx, int cy) {
    uint32_t since = since_press(s);
    if (since == 0xFFFFFFFFu || since > RIPPLE_LIFE) {
        kso_px(c, cx, cy, true);                     /* idle: just the origin dot */
        return;
    }
    int speed = 24 + (int)s->wpm / 2;                /* px per second */
    int r = (int)((since * (uint32_t)speed) / 1000u);
    if (r > 100) r = 100;
    if (r >= 1) {
        ring(c, cx, cy, r, 1);                       /* leading edge, solid */
        ring(c, cx, cy, r - 4, 2);                   /* mid ring, dithered */
        ring(c, cx, cy, r - 8, 4);                   /* inner echo, sparse */
    }
    if (since < 160u) {                              /* impact splash, very fresh */
        kso_fill_circle(c, cx, cy, 2 + (int)(since / 40u), true);
    } else if (since < 400u) {
        kso_fill_circle(c, cx, cy, 2, true);
    }
}

/* 10-segment energy bar along the bottom. */
static void energy_bar(kso_canvas_t *c, const kso_state_t *s, int y) {
    int e = energy_of(s);
    for (int i = 0; i < 10; i++) {
        if (i < e) kso_fill_rect(c, 2 + i * 6, y, 5, 5, true);
        else kso_rect(c, 2 + i * 6, y, 5, 5, true);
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
    int amp = (int)((300u - since) / 100u);         /* 3..0, decaying */
    if (amp > 3) amp = 3;
    uint32_t h = hash32((s->now_ms / 50u) * 2654435761u + s->left_presses + s->right_presses);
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
    /* ripple from the last key's position, then re-mark the hot key on top */
    ripple(c, s, gx + lc * kw + 4, gy + lr * kh + 5);
    kso_fill_rect(c, gx + lc * kw, gy + lr * kh, 8, 10, true);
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
