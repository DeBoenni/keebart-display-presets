// Animation: always
/*
 * PoC 48 — "Streak Flame" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated. Heat (0..8) comes from wpm plus how long ago the last key
 * landed, and a static streak counter grows with every press and is broken by
 * STREAK_GAP_MS of silence; the sim only advances when now_ms moves forward
 * (wrap-safe), so the same timestamp renders the identical frame. The flame
 * swells, sways and sparks with that activity.
 *
 * Left:  outlined flame with a filled core over two logs, rising sparks,
 *        ground line, STREAK title and heat pips.
 * Right: big streak number, ON FIRE / COOLING banner (blinks while hot),
 *        heat bar with a travelling marker, WPM, taps, last key.
 */
#include "oled_canvas.h"

#define STREAK_GAP_MS 8000u /* silence that breaks the streak */

static uint32_t last_seen_ms;  /* last now_ms the sim advanced at */
static uint32_t seen_presses;  /* press total when the sim last ran */
static uint8_t  primed;         /* seen_presses has a baseline */
static uint16_t streak;        /* current unbroken-press streak */

/* Advance the sim only when now_ms strictly moves forward (wrap-safe), so the
   same now_ms always renders the identical frame. */
static void sim_advance(const kso_state_t *s) {
    uint32_t d = s->now_ms - last_seen_ms;
    if (d == 0u || d > 0x80000000u) return;
    uint32_t total = s->left_presses + s->right_presses;
    if (primed == 0u) {
        primed = 1u;
        seen_presses = total;
    } else if (total > seen_presses) {
        uint32_t k = (uint32_t)streak + (total - seen_presses);
        streak = k > 999u ? 999u : (uint16_t)k;
        seen_presses = total;
    } else if (s->last_press_ms != 0u &&
               s->now_ms - s->last_press_ms > STREAK_GAP_MS) {
        streak = 0u;
    }
    last_seen_ms = s->now_ms;
}

/* 0..6: how fresh the last key press still is. */
static int recency(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (since >= 2500u) return 0;
    return (int)((2500u - since) / 400u);
}

/* 0..8: typing heat from wpm + recency (flame size/intensity, not layout). */
static int heat_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12 + recency(s);
    return e > 8 ? 8 : e;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* 3-digit number in 3x-scaled 5x7 font, centered on x=32. */
static void draw_big3(kso_canvas_t *c, int y, uint16_t v) {
    char n[4] = {
        (char)('0' + (v / 100u) % 10u),
        (char)('0' + (v / 10u) % 10u),
        (char)('0' + v % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    int x0 = 32 - (w * 3) / 2;
    for (const char *p = n; *p != '\0'; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + (int)(p - n) * 18 + col * 3, y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int heat = heat_of(s);
    int h = 10 + heat * 5;
    if (streak >= 20u) h += 8;
    else if (streak >= 8u) h += 4;
    if (h > 60) h = 60;
    int hwm = 2 + heat + (streak >= 20u ? 2 : 0);
    if (hwm > 12) hwm = 12;
    if (h <= 0) h = 1; /* guard the divisor below */

    kso_draw_text_centered(c, 32, 2, "STREAK", true);

    /* logs + ground line */
    kso_fill_rect(c, 20, 112, 10, 4, true);
    kso_fill_rect(c, 34, 112, 10, 4, true);
    kso_hline(c, 8, 117, 48, true);

    /* flame: outline rows plus a solid core at the base, swaying tip */
    int cx = 32, base = 111;
    for (int t = 0; t < h; t++) {
        int y = base - t;
        int shrink = (h - t) * hwm / h;
        int wob = (kso_sin32(s->now_ms / 55u + (uint32_t)t * 5u) * 2 +
                   kso_sin32(s->now_ms / 120u + (uint32_t)t * 9u)) / 127;
        int hw = shrink + wob;
        if (hw < 1) hw = 1;
        if (hw > hwm + 2) hw = hwm + 2;
        int cxr = cx;
        if (t > h - 7) cxr += (kso_sin32(s->now_ms / 90u) * 3) / 127;
        kso_px(c, cxr - hw, y, true);
        kso_px(c, cxr + hw, y, true);
        if (t < h / 2) {
            int hw2 = hw - 2;
            if (hw2 < 1) hw2 = 1;
            kso_hline(c, cxr - hw2, y, 2 * hw2 + 1, true);
        }
    }

    /* sparks rising above the flame */
    int span = h + 24;
    for (int i = 0; i < 3; i++) {
        int sy = base - h - 2 -
                 (int)((s->now_ms / 70u + (uint32_t)i * 37u) % (uint32_t)span);
        int sx = cx + (kso_sin32(s->now_ms / 200u + (uint32_t)i * 11u) * 6) / 127;
        kso_px(c, sx, sy, true);
        if ((i & 1) == 0) kso_px(c, sx + 1, sy + 1, true);
    }

    /* heat pips */
    kso_draw_text(c, 2, 120, "HEAT", true);
    for (int i = 0; i < 8; i++) {
        int x = 30 + i * 4;
        kso_rect(c, x, 120, 3, 3, true);
        if (i < heat) kso_px(c, x + 1, 121, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int heat = heat_of(s);
    kso_draw_text_centered(c, 32, 2, "STREAK", true);
    draw_big3(c, 12, streak);

    /* status banner: ON FIRE blinks inverted while hot, else COOLING */
    int hot = (streak >= 12u) || (heat >= 7);
    if (hot && ((s->now_ms / 350u) & 1u) == 0u) {
        kso_fill_rect(c, 4, 42, 56, 11, true);
        kso_draw_text_centered(c, 32, 44, "ON FIRE", false);
    } else {
        kso_rect(c, 4, 42, 56, 11, true);
        kso_draw_text_centered(c, 32, 44, hot ? "ON FIRE" : "COOLING", true);
    }

    /* heat bar with a marker sweeping along it */
    kso_draw_text(c, 2, 60, "HEAT", true);
    kso_rect(c, 2, 68, 60, 8, true);
    int hw = heat * 58 / 8;
    if (hw > 0) kso_fill_rect(c, 3, 69, hw, 6, true);
    int mx = 2 + (int)((s->now_ms / 90u) % 58u);
    kso_vline(c, mx, 68, 8, true);

    kso_draw_text(c, 2, 84, "WPM", true);
    draw_u32(c, 26, 84, s->wpm);
    kso_draw_text(c, 2, 96, "TAPS", true);
    draw_u32(c, 30, 96, (s->left_presses + s->right_presses) % 100000u);
    kso_draw_text(c, 2, 114, "KEY", true);
    kso_draw_text(c, 26, 114, s->last_key[0] ? s->last_key : "-", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    sim_advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
