// Animation: balanced
/*
 * PoC 216 — "Chibi Stroll" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: while wpm > 0 the chibi walks (wpm sets the walking speed);
 * when wpm == 0 it stands and breathes in place. Poles and marquees are
 * driven by now_ms.
 *
 * Left:  a 12x16 chibi walking L<->R on a ground line over two parallax pole
 *        layers (far poles scroll at half speed), 4-frame walk cycle, idle
 *        breathing when wpm == 0.
 * Right: a 3x-scaled font marquee scrolling the layer name (or "CHIBI WALK"),
 *        a second marquee with a mood phrase, and a WPM speed bar.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: each leg of the stroll is ease_in_out — the chibi decelerates
 *     into each end of the walk and accelerates out, and the first tick of
 *     every leg is a 1px anticipation counter-step before the turn. A 1px
 *     step bounce rides the 400ms walk cycle (follow-through on each step).
 *   Layers: HERO = the chibi (eased legs, counter-step turns, step bounce);
 *     SUPPORT = near poles + walk cycle; TEXTURE = far poles, drawn through
 *     the Bayer matrix at half density for atmospheric depth while scrolling
 *     at half speed. Marquees stay linear (status text, spec-exempt).
 *   Timing: walk tick quantized 60->100ms, walk cycle 400ms, marquee step
 *     70->100ms; all periods are multiples of 100ms.
 */
#include "oled_canvas.h"

#define GROUND_Y 106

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
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256 + 8u)) * 128) / 127;
}

static int wrap_mod(int v, int m) {
    int r = v % m;
    if (r < 0) r += m;
    return r;
}

/* One pole: vertical line of height h on the ground with a tip dot. */
static void pole(kso_canvas_t *c, int x, int h) {
    kso_vline(c, x, GROUND_Y - h, h, true);
    kso_px(c, x, GROUND_Y - h - 1, true);
}

/* Far pole drawn through the Bayer matrix at reduced density: atmospheric
 * perspective for the TEXTURE layer (half scroll + half density = far). */
static void pole_dither(kso_canvas_t *c, int x, int h, int level) {
    for (int y = GROUND_Y - h; y < GROUND_Y; y++) {
        if (bayer_on(x, y, level)) kso_px(c, x, y, true);
    }
    if (bayer_on(x, GROUND_Y - h - 1, level)) kso_px(c, x, GROUND_Y - h - 1, true);
}

/* 12x16 chibi at (x, y); frame 0..3 walk cycle when walking. */
static void draw_chibi(kso_canvas_t *c, int x, int y, int frame, bool walking) {
    kso_round_rect(c, x, y, 12, 8, 3, true);               /* head */
    kso_px(c, x + 3, y + 3, true);                         /* eyes */
    kso_px(c, x + 8, y + 3, true);
    if (walking) {
        kso_px(c, x + 5, y + 5, true);                      /* open mouth */
    } else {
        kso_hline(c, x + 4, y + 5, 4, true);                /* idle smile */
    }
    kso_rect(c, x + 2, y + 8, 8, 4, true);                  /* body */
    switch (frame) {                                        /* legs */
    case 0:
        kso_vline(c, x + 3, y + 12, 4, true);
        kso_vline(c, x + 8, y + 12, 4, true);
        break;
    case 1:
        kso_line(c, x + 3, y + 12, x + 1, y + 15, true);
        kso_line(c, x + 8, y + 12, x + 10, y + 15, true);
        break;
    case 2:
        kso_vline(c, x + 4, y + 12, 4, true);
        kso_vline(c, x + 7, y + 12, 4, true);
        break;
    default:
        kso_line(c, x + 3, y + 12, x + 5, y + 15, true);
        kso_line(c, x + 8, y + 12, x + 6, y + 15, true);
        break;
    }
    if (walking) {                                          /* arm swing */
        if (frame == 1 || frame == 2) kso_px(c, x - 1, y + 9, true);
        else kso_px(c, x + 12, y + 9, true);
    }
}

/* One 5x7 glyph at 3x. */
static void draw_glyph3(kso_canvas_t *c, int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 3, y + row * 3, 3, 3, true);
            }
        }
    }
}

/* 3x marquee: text scrolls leftwards through the full 64 px width.
 * Linear on purpose — status marquee, exempt from easing per spec. */
static void marquee3(kso_canvas_t *c, const char *t, int y, uint32_t ms) {
    int w = kso_text_width(t) * 3;
    int period = w + 30;
    if (period <= 0) return;
    int shift = (int)((ms / 100u) % (uint32_t)period);
    for (int pass = 0; pass < 2; pass++) {
        int base = -shift + pass * period;
        for (int i = 0; t[i]; i++) {
            int gx = base + i * 18;
            if (gx > (int)KSO_WIDTH - 1) break;
            if (gx < -15) continue;
            draw_glyph3(c, gx, y, t[i]);
        }
    }
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int wpm = s->wpm > 120 ? 120 : (int)s->wpm;
    /* world scroll in px; wpm == 0 freezes the world, chibi idles */
    uint32_t scroll = (s->now_ms / 100u) * (uint32_t)(wpm > 0 ? 1 + wpm / 40 : 0);

    /* far parallax poles: every 28 px, half scroll, Bayer-dithered (TEXTURE) */
    for (int i = 0; i < 5; i++) {
        int x = wrap_mod(i * 28 - (int)((scroll / 2u) % 84u), 84) - 10;
        pole_dither(c, x, 12, 8);
    }
    /* near poles: every 44 px, full scroll, taller (SUPPORT) */
    for (int i = 0; i < 4; i++) {
        int x = wrap_mod(i * 44 - (int)(scroll % 108u), 108) - 22;
        pole(c, x, 24);
    }
    kso_hline(c, 0, GROUND_Y, (int)KSO_WIDTH, true);

    int cx, frame = 0, bob = 0;
    bool walking = wpm > 0;
    if (walking) {
        int v = 1 + wpm / 40;                               /* px per 100 ms tick */
        uint32_t ticks = s->now_ms / 100u;                  /* quantized tick */
        int total = (int)KSO_WIDTH - 12;                    /* 52 px of travel */
        uint32_t q = (ticks * (uint32_t)v) % (uint32_t)(2 * total);
        bool leg = q < (uint32_t)total;
        int p = (int)((leg ? q : q - (uint32_t)total) * 256u / (uint32_t)total);
        int e = ease_in_out(p);
        /* HERO: eased legs — decelerate into each end, accelerate out; the
         * first tick of each leg is a 1px anticipation counter-step */
        cx = leg ? total * e / 256 : total - total * e / 256;
        if (p < 13) cx += leg ? -1 : 1;
        frame = (int)(ticks % 4u);                          /* 400ms walk cycle */
        bob = (frame == 1 || frame == 3) ? -1 : 0;          /* step bounce */
    } else {
        cx = 26;
        bob = kso_sin32(s->now_ms / 400u) / 100;           /* -1..1 breathing */
    }
    draw_chibi(c, cx, GROUND_Y - 16 + bob, frame, walking);

    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "CHIBI WALK";
    marquee3(c, lname, 24, s->now_ms);
    const char *mood = s->wpm == 0u ? "STANDING BY"
                     : (s->wpm > 80u ? "ZOOM ZOOM!" : "ON THE MOVE");
    marquee3(c, mood, 56, s->now_ms + 500u);

    /* speed bar from wpm (intensity, not layout) */
    kso_draw_text(c, 4, 96, "SPD", true);
    kso_rect(c, 4, 106, 56, 9, true);
    int w = s->wpm > 120 ? 120 : (int)s->wpm;
    if (w > 0) kso_fill_rect(c, 5, 107, w * 54 / 120, 7, true);

    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_draw_text(c, 46, 120, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
