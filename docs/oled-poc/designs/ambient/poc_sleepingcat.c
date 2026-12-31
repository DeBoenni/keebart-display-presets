// Animation: balanced
/*
 * PoC 204 — "Sleeping Cat" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a cat nap that wakes while you type. Awake = last press
 * within 3 s (wrap-safe subtraction). The curled cat breathes (body radius
 * +-1 px); while asleep "Z z z" floats up. While awake the right half
 * shows the cat sitting up with a 2-frame paw tap — paw rate scales with
 * wpm — plus a 3x-scaled last_key glyph.
 *
 * Left:  cushion close-up: curled breathing cat, rising "Z z z" when idle
 *        > 3 s, open eyes + tail-tip wag while typing, state line at bottom.
 * Right: asleep: night sky — crescent moon, twinkling stars, dozing cat + Zzz.
 *        awake: cat sits up, 2-frame paw tap (rate = wpm), big last_key glyph.
 */
#include "oled_canvas.h"

/* 1 while the last press is within 3 s, else 0 (wrap-safe). */
static int awake_of(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    if (s->now_ms < s->last_press_ms) return 0;
    return (s->now_ms - s->last_press_ms) <= 3000u ? 1 : 0;
}

/* Breathing offset -1/0/+1, period ~5.8 s. */
static int breath(uint32_t now_ms) {
    int v = kso_sin32(now_ms / 180u);
    if (v >= 64) return 1;
    if (v <= -64) return -1;
    return 0;
}

/* 2-frame animation period in ms from wpm (faster typing = faster tap). */
static int beat_period(int wpm) {
    int p = 900 - wpm * 6;
    if (p < 150) p = 150;
    return p;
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

/* Rising "Z z z": three Z glyphs climbing and wrapping. */
static void zzz(kso_canvas_t *c, int cx, int base_y, uint32_t now_ms) {
    for (int i = 0; i < 3; i++) {
        int ph = (int)((now_ms / 500u + (uint32_t)i * 11u) % 30u);
        int y = base_y - ph;
        int x = cx + i * 5 + (kso_sin32(now_ms / 300u + (uint32_t)i * 7u) * 2) / 127;
        if (y >= 2) kso_draw_char(c, x, y, 'Z', true);
    }
}

/* Curled cat: body circle radius r, head at upper right, ears, eyes, tail arc. */
static void curled_cat(kso_canvas_t *c, int cx, int cy, int r, int awake,
                       uint32_t now_ms, int wpm) {
    kso_fill_circle(c, cx, cy, r, true);
    int hr = r * 2 / 3;
    if (hr < 3) hr = 3;
    int hx = cx + r - hr / 2;
    int hy = cy - r / 3;
    kso_fill_circle(c, hx, hy, hr, true);
    /* ears */
    kso_px(c, hx - hr / 2 - 1, hy - hr, true);
    kso_px(c, hx - hr / 2, hy - hr - 1, true);
    kso_px(c, hx + hr / 2, hy - hr, true);
    kso_px(c, hx + hr / 2 + 1, hy - hr - 1, true);
    /* eyes: closed lines when asleep, open dots when awake */
    if (awake) {
        kso_px(c, hx - hr / 3, hy, true);
        kso_px(c, hx + hr / 3, hy, true);
    } else {
        kso_hline(c, hx - hr / 3 - 1, hy, 2, true);
        kso_hline(c, hx + hr / 3, hy, 2, true);
    }
    /* tail wrapped around the left side of the body */
    for (int k = 0; k < 9; k++) {
        uint32_t ph = (uint32_t)(20 + k * 2);
        int tx = cx + (kso_sin32(ph) * (r - 1)) / 127;
        int ty = cy + (kso_sin32(ph + 8u) * (r - 1)) / 127;
        kso_px(c, tx, ty, true);
        /* tail tip wags on the beat while awake */
        if (k == 8 && awake) {
            int frame = (int)((now_ms / (uint32_t)beat_period(wpm)) & 1u);
            kso_px(c, tx + frame, ty - 1, true);
        }
    }
}

/* Sitting cat: body on the ground at base_y, head above, 2-frame paw tap. */
static void sitting_cat(kso_canvas_t *c, int cx, int base_y, uint32_t now_ms, int wpm) {
    int by = base_y + breath(now_ms);
    kso_fill_round_rect(c, cx - 10, by - 18, 20, 18, 6, true);   /* body */
    int hy = by - 18 - 7;
    kso_fill_circle(c, cx, hy, 8, true);                           /* head */
    /* ears */
    kso_line(c, cx - 7, hy - 4, cx - 5, hy - 11, true);
    kso_line(c, cx - 5, hy - 11, cx - 1, hy - 6, true);
    kso_line(c, cx + 7, hy - 4, cx + 5, hy - 11, true);
    kso_line(c, cx + 5, hy - 11, cx + 1, hy - 6, true);
    /* open eyes + nose */
    kso_px(c, cx - 3, hy - 1, true);
    kso_px(c, cx + 2, hy - 1, true);
    kso_px(c, cx, hy + 2, true);
    /* 2-frame paw tap, rate from wpm */
    int frame = (int)((now_ms / (uint32_t)beat_period(wpm)) & 1u);
    int py = by - 4 - frame * 3;
    kso_vline(c, cx + 9, py, 4, true);
    kso_px(c, cx + 10, py, true);
    /* tail curling out to the left */
    kso_line(c, cx - 10, by - 2, cx - 14, by - 6, true);
    kso_line(c, cx - 14, by - 6, cx - 12, by - 9, true);
}

/* scale x scaled glyph from the 5x7 font. */
static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int awake = awake_of(s);
    kso_draw_text_centered(c, 32, 2, awake ? "AWAKE" : "SLEEPING", true);
    /* cushion */
    kso_fill_round_rect(c, 6, 98, 52, 14, 6, true);
    kso_round_rect(c, 10, 101, 44, 8, 4, false);
    /* curled cat on the cushion, breathing */
    int r = 14 + breath(s->now_ms);
    curled_cat(c, 26, 86, r, awake, s->now_ms, (int)s->wpm);
    if (!awake) zzz(c, 42, 64, s->now_ms);
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, awake ? "AWAKE" : "Zzz", true);
    kso_draw_text(c, 34, 120, "W", true);
    draw_u32(c, 42, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int awake = awake_of(s);
    if (!awake) {
        /* night sky: crescent moon, twinkling stars, dozing cat, Zzz */
        kso_fill_circle(c, 16, 18, 7, true);
        kso_fill_circle(c, 19, 15, 6, false);
        for (int i = 0; i < 7; i++) {
            uint32_t n = (uint32_t)i * 2654435761u + 99u;
            int x = 30 + (int)((n >> 20) % 30u);
            int y = 6 + (int)((n >> 12) % 24u);
            if (((s->now_ms / 400u + (uint32_t)i * 5u) % 4u) != 0u) kso_px(c, x, y, true);
        }
        kso_draw_text_centered(c, 32, 40, "Z z z", true);
        curled_cat(c, 40, 102, 11, 0, s->now_ms, 0);
        zzz(c, 52, 88, s->now_ms);
        kso_draw_text(c, 2, 120, "SLEEP", true);
        kso_draw_text(c, 40, 120, "W", true);
        draw_u32(c, 48, 120, s->wpm);
    } else {
        kso_draw_text_centered(c, 32, 2, "AWAKE!", true);
        sitting_cat(c, 24, 104, s->now_ms, (int)s->wpm);
        if (s->last_key[0]) big_char(c, 44, 10, s->last_key[0], 3);
        kso_hline(c, 0, 116, 64, true);
        kso_draw_text(c, 2, 120, "KEY", true);
        if (s->last_key[0]) kso_draw_text(c, 24, 120, s->last_key, true);
        else kso_draw_text(c, 24, 120, "-", true);
        kso_draw_text(c, 44, 120, "W", true);
        draw_u32(c, 50, 120, s->wpm);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
