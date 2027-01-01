// Animation: balanced
/*
 * PoC 208 — "Chibi Mood Face" (OLED 64x128, Sofle Choc Pro).
 *
 * A chibi face whose expression follows typing energy (wpm + recency):
 * idle smile, happy ^^, fast > <, and strained >_< with a sweat drop when
 * the board is being hammered. The face bobs gently, blinks on a slow
 * period, and its ahoge flicks in the wind.
 *
 * Left:  big ~30x30 chibi head, expression tier from typing energy,
 *        periodic blink, energy bar and key counter at the bottom.
 * Right: smaller face, mood word (CHILL / HYPE / PANIC) with blinking
 *        cursor, layer name, 3x-scaled WPM digits.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the blink is now a 300ms three-phase phrase every 4200ms —
 *     100ms closing (half-lid anticipation), 100ms shut, 100ms opening —
 *     instead of a binary 200ms blackout. The panic sweat drop falls on an
 *     ease_in curve (gravity accelerates) and Bayer-fades as it drops.
 *   Layers: HERO = the expression itself (tier changes + blink phrase);
 *     SUPPORT = the bob, ahoge flick and sweat drop; TEXTURE = the slow
 *     idle bob drift. The mood word and counters are status text and stay
 *     static (restraint).
 *   Timing: all periods quantized to 100ms (blink 4200ms, sweat fall 800ms,
 *     bob 3200ms, ahoge/mouth 300ms phases).
 */
#include "oled_canvas.h"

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
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */
static inline int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

/* Typing energy 0..8 from wpm + recency. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2500u) e += (int)((2500u - since) / 400u);
    }
    if (e > 8) e = 8;
    return e;
}

/* Expression tier 0..3 from energy. */
static int tier_of(int e) {
    if (e <= 1) return 0;   /* idle smile   */
    if (e <= 4) return 1;   /* happy ^^     */
    if (e <= 6) return 2;   /* fast > <     */
    return 3;               /* strained >_< */
}

static const char *mood_word(int tier) {
    if (tier == 0) return "CHILL";
    if (tier == 1) return "HYPE";
    return "PANIC";
}

/* Periodic blink as a 300ms three-phase phrase every 4200ms: 100ms closing
 * (half-lid anticipation), 100ms shut, 100ms opening. Returns the eye style
 * override (-1 = none, 3 = shut, 4 = half-lid). */
static int blink_style(uint32_t now_ms) {
    uint32_t bp = now_ms % 4200u;
    if (bp < 3900u) return -1;
    if (bp < 4000u) return 4;   /* closing: half-lid */
    if (bp < 4100u) return 3;   /* shut */
    return 4;                   /* opening: half-lid */
}

/* Gentle bob, about -2..2 px on a 3.2 s period (100ms-quantized). */
static int bob_of(uint32_t now_ms, uint32_t phase) {
    return (kso_sin32(now_ms / 100u + phase) * 3) / 127;
}

/* Ring outline of radius r, ~1.5 px thick. */
static void ring_outline(kso_canvas_t *c, int cx, int cy, int r) {
    int r2 = r * r;
    int ri = (r - 1) * (r - 1) + (r - 1);
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r2 && d2 >= ri) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* One eye centred at (ex, ey). style: 0 open, 1 caret ^, 2 angle >/<,
 * 3 shut, 4 half-lid (blink closing/opening frame). */
static void eye(kso_canvas_t *c, int ex, int ey, int style, bool left_side) {
    if (style == 3) {
        kso_hline(c, ex - 2, ey, 5, true);
        return;
    }
    if (style == 4) {
        kso_fill_rect(c, ex - 1, ey, 3, 2, true);
        return;
    }
    if (style == 0) {
        kso_fill_rect(c, ex - 1, ey - 2, 3, 4, true);
        return;
    }
    if (style == 1) {                       /* ^ */
        kso_px(c, ex - 2, ey + 2, true);
        kso_px(c, ex - 1, ey + 1, true);
        kso_px(c, ex,     ey,     true);
        kso_px(c, ex + 1, ey + 1, true);
        kso_px(c, ex + 2, ey + 2, true);
        return;
    }
    /* style 2: > for the left eye, < for the right eye */
    int o = left_side ? -1 : 1;
    kso_px(c, ex + o, ey - 1, true);
    kso_px(c, ex,     ey,     true);
    kso_px(c, ex + o, ey + 1, true);
    kso_px(c, ex,     ey - 1, true);
    kso_px(c, ex,     ey + 1, true);
}

/* Mouth centred at (cx, my), per tier. */
static void mouth(kso_canvas_t *c, int cx, int my, int tier, uint32_t now_ms) {
    if (tier == 0) {                       /* idle smile: shallow U */
        for (int dx = -5; dx <= 5; dx++)
            kso_px(c, cx + dx, my + (dx * dx) / 12, true);
    } else if (tier == 1) {                /* happy: filled open smile */
        for (int dx = -6; dx <= 6; dx++) {
            int top = my + (dx * dx) / 8;
            for (int y = top; y <= my + 4; y++) kso_px(c, cx + dx, y, true);
        }
    } else if (tier == 2) {                /* fast: small open "o" */
        kso_fill_circle(c, cx, my + 2, 2, true);
        kso_fill_circle(c, cx, my + 2, 1, false);
    } else {                               /* strained: wavy animated mouth */
        for (int dx = -6; dx <= 6; dx++)
            kso_px(c, cx + dx,
                   my + kso_sin32((uint32_t)(dx * 5) + now_ms / 300u) / 64, true);
    }
}

/* Chibi head: outline, hair fringe + ahoge, eyes, mouth, optional sweat. */
static void chibi_face(kso_canvas_t *c, int cx, int cy, int r, int tier,
                      uint32_t now_ms) {
    ring_outline(c, cx, cy, r);

    /* hair fringe across the forehead */
    int fr = r - 4;
    kso_hline(c, cx - fr, cy - r + 4, 2 * fr + 1, true);
    kso_px(c, cx - 5, cy - r + 6, true);
    kso_px(c, cx,     cy - r + 6, true);
    kso_px(c, cx + 5, cy - r + 6, true);

    /* ahoge: one hair flicking in the wind */
    int wag = (kso_sin32(now_ms / 300u) * 3) / 127;
    kso_line(c, cx, cy - r, cx + 2 + wag, cy - r - 5, true);

    int ex = r / 2 + 2;
    int ey = cy - 2;
    int bstyle = blink_style(now_ms);
    int style = (bstyle >= 0 && tier < 3) ? bstyle
              : (tier == 0 ? 0 : (tier == 1 ? 1 : 2));
    eye(c, cx - ex, ey, style, true);
    eye(c, cx + ex, ey, style, false);

    if (tier == 3) {                        /* strained brows */
        kso_line(c, cx - ex - 2, ey - 4, cx - ex + 2, ey - 3, true);
        kso_line(c, cx + ex + 2, ey - 4, cx + ex - 2, ey - 3, true);
    }

    mouth(c, cx, cy + r / 2 + 1, tier, now_ms);

    if (tier == 3) {                        /* sweat drop: ease_in fall
                                             * (gravity) + Bayer fade-out */
        int sx = cx + r - 3;
        uint32_t sp = now_ms % 800u;
        int p = (int)(sp * 256u / 800u);
        int sy = cy - r + 2 + 8 * ease_in(p) / 256;
        int level = 16 - (int)(sp * 16u / 800u);
        if (bayer_on(sx, sy, level)) kso_px(c, sx, sy, true);
        if (bayer_on(sx, sy + 1, level)) kso_px(c, sx, sy + 1, true);
        if (bayer_on(sx - 1, sy + 2, level)) kso_px(c, sx - 1, sy + 2, true);
        if (bayer_on(sx, sy + 2, level)) kso_px(c, sx, sy + 2, true);
        if (bayer_on(sx + 1, sy + 2, level)) kso_px(c, sx + 1, sy + 2, true);
    }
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

/* 3x-scaled digits, like the status PoC's big WPM. */
static void draw_big3(kso_canvas_t *c, int cx, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, cx - w / 2 + (int)(p - n) * 18 + col * 3,
                                  y + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int e = energy_of(s);
    int tier = tier_of(e);
    int cy = 54 + bob_of(s->now_ms, 0u);

    kso_draw_text_centered(c, 32, 2, "CHIBI", true);
    chibi_face(c, 32, cy, 15, tier, s->now_ms);

    /* energy bar */
    kso_rect(c, 8, 108, 48, 8, true);
    int fill = (e * 46) / 8;
    if (fill > 0) kso_fill_rect(c, 9, 109, fill, 6, true);

    kso_draw_text(c, 2, 120, "KEYS", true);
    draw_u32(c, 32, 120, s->left_presses + s->right_presses);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int e = energy_of(s);
    int tier = tier_of(e);
    const char *mood = mood_word(tier);
    int cy = 30 + bob_of(s->now_ms, 16u);

    chibi_face(c, 16, cy, 10, tier, s->now_ms);

    /* mood word + blinking cursor */
    kso_draw_text(c, 32, 24, mood, true);
    if (((s->now_ms / 200u) & 1u) == 0u) {
        kso_draw_text(c, 32 + kso_text_width(mood) + 1, 24, "_", true);
    }

    /* layer name, truncated to 8 chars */
    char buf[9];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 8; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, 44, buf, true);

    kso_hline(c, 4, 56, 56, true);
    kso_draw_text_centered(c, 32, 62, "WPM", true);
    draw_big3(c, 32, 74, s->wpm);

    kso_hline(c, 4, 102, 56, true);
    kso_draw_text(c, 2, 108, "KEYS", true);
    draw_u32(c, 32, 108, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
