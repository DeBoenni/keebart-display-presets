// Animation: balanced
/*
 * PoC 223 — "Weather Icon Forecast" (OLED 64x128, Sofle Choc Pro).
 *
 * A cycling weather glyph with a big temperature on one half and a
 * 4-slot forecast strip on the other. Pure function of now_ms + state
 * (no mutable state). Weather type cycles every 4 s:
 * sun -> rain -> snow -> storm, with an eased crossfade at each boundary.
 * The highlighted forecast slot is the total press count mod 4, so every
 * key press advances the strip; the current slot is drawn inverted, and
 * the inversion crossfades over 200 ms after each press. wpm sets the
 * precipitation slant.
 *
 * Left:  big animated 32 px glyph (breathing sun rays / falling rain /
 *        drifting snow / flashing bolt) + big temperature.
 * Right: 2x2 forecast slots with mini glyph + hi/lo, current slot
 *        inverted, countdown bar to the next change, WPM, marquee.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_out for the new glyph's enter and the inversion fade-in,
 *   ease_in for the old glyph's exit and the anticipation dim, ease_in_out
 *   for the sun's ray breathe. All durations are multiples of 100 ms;
 *   motion is computed per frame from now_ms.
 *   Layers: HERO = the big glyph (anticipation: dims for 100 ms before each
 *   4000 ms boundary -> old glyph exits up 2 px with ease_in over 200 ms
 *   while the new glyph enters from 2 px below with ease_out over 300 ms —
 *   a dither-density + position crossfade per spec). SUPPORT = the four
 *   mini glyphs (animation clocks staggered 100 ms per slot, capped 400 ms)
 *   and the slot inversion crossfade (200 ms ease_out after each press).
 *   TEXTURE = Bayer dither across all fades. Restraint: the countdown bar
 *   stays linear (it is time-remaining telemetry, not a move) and the
 *   temperature digits never overshoot. One wow moment per 4000 ms cycle.
 */
#include "oled_canvas.h"

#define WX_PERIOD_MS 4000u

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (exits) */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {              /* symmetric swell / settle */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256 - 8;          /* -8..8: rising half sine */
    return ((kso_sin32((uint32_t)(phase & 31)) + 127) * 128) / 127;
}

/* 4x4 Bayer threshold for 1-bit fades: a pixel is on when its threshold is
   below `level` (0..16), so level simulates opacity. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, true);
}

/* Content pixel during an inversion crossfade: knocked out where the Bayer
   threshold is below inv_level, lit otherwise. */
static void cpx(kso_canvas_t *c, int x, int y, int inv_level) {
    if (inv_level <= 0) { kso_px(c, x, y, true); return; }
    if (inv_level >= 16) { kso_px(c, x, y, false); return; }
    if (BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)inv_level)
        kso_px(c, x, y, false);
    else
        kso_px(c, x, y, true);
}

/* Bresenham line through the Bayer dither at `level`. */
static void dline(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dpx(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Bresenham line through the inversion crossfade. */
static void cline(kso_canvas_t *c, int x0, int y0, int x1, int y1, int inv_level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        cpx(c, x0, y0, inv_level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Filled circle through the Bayer dither at `level`. */
static void dfill_circle(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) dpx(c, cx + dx, cy + dy, level);
}

/* Filled circle through the inversion crossfade. */
static void dfill_circle_c(kso_canvas_t *c, int cx, int cy, int r, int inv_level) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) cpx(c, cx + dx, cy + dy, inv_level);
}

/* Filled round rect through the Bayer dither at `level`. */
static void dfill_round_rect(kso_canvas_t *c, int x, int y, int w, int h, int r,
                             int level) {
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            int inside;
            if (i >= r && i < w - r) inside = 1;
            else if (j >= r && j < h - r) inside = 1;
            else {
                int cx = i < r ? r : w - 1 - r;
                int cy = j < r ? r : h - 1 - r;
                int dx = i - cx, dy = j - cy;
                inside = dx * dx + dy * dy <= r * r + r / 2;
            }
            if (inside) dpx(c, x + i, y + j, level);
        }
    }
}

/* 0 sun, 1 rain, 2 snow, 3 storm */
static int wx_type(uint32_t now) {
    return (int)((now / WX_PERIOD_MS) % 4u);
}

static uint32_t hash8(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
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

static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void big_text_centered(kso_canvas_t *c, int cx, int y, const char *t,
                              int scale, bool on) {
    int len = 0;
    while (t[len]) len++;
    int w = len * 6 * scale - scale;
    int x = cx - w / 2;
    for (int i = 0; i < len; i++) {
        big_char(c, x, y, t[i], scale, on);
        x += 6 * scale;
    }
}

/* cloud blob ~20x11 px centered at (cx, cy), through the Bayer dither */
static void cloud_d(kso_canvas_t *c, int cx, int cy, int level) {
    dfill_circle(c, cx - 6, cy + 2, 4, level);
    dfill_circle(c, cx, cy, 5, level);
    dfill_circle(c, cx + 6, cy + 2, 4, level);
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 13; i++)
            dpx(c, cx - 6 + i, cy + 2 + j, level);
}

/* Big 32 px glyph drawn at vertical offset dy through the Bayer dither at
   `level` — used for the eased enter/exit crossfade at cycle boundaries.
   Precipitation clocks are staggered 100 ms per element (capped 500 ms). */
static void big_glyph_d(kso_canvas_t *c, const kso_state_t *s, int type,
                        int dy, int level) {
    uint32_t now = s->now_ms;
    int cy = 40 + dy;
    if (type == 0) {                                   /* sun, spinning rays */
        dfill_circle(c, 32, cy, 9, level);
        for (int y = cy - 5; y <= cy + 5; y++)
            for (int x = 27; x <= 37; x++)
                if ((x - 32) * (x - 32) + (y - cy) * (y - cy) <= 25)
                    kso_px(c, x, y, false);            /* inner knockout */
        /* rays breathe 13..15 px on a 2000 ms eased (ease_in_out) cycle */
        int bp = (int)((now % 2000u) * 256u / 2000u);
        int half = bp < 128 ? bp * 2 : (256 - bp) * 2;
        int r1 = 13 + ease_in_out(half) * 2 / 256;
        for (int i = 0; i < 8; i++) {
            uint32_t a = now / 200u + (uint32_t)i * 4u;
            int x0 = 32 + (kso_sin32(a + 8u) * 11) / 127;
            int y0 = cy + (kso_sin32(a) * 11) / 127;
            int x1 = 32 + (kso_sin32(a + 8u) * r1) / 127;
            int y1 = cy + (kso_sin32(a) * r1) / 127;
            dline(c, x0, y0, x1, y1, level);
        }
    } else if (type == 1) {                            /* cloud + rain */
        cloud_d(c, 32, 33 + dy, level);
        int slant = (int)s->wpm / 24;                 /* wind from wpm */
        for (int i = 0; i < 4; i++) {
            uint32_t ti = now - (uint32_t)(i % 4) * 100u;   /* stagger */
            int x = 22 + i * 6;
            int y = 44 + dy + (int)((ti / 100u + (uint32_t)i * 7u) % 12u);
            dline(c, x, y, x - slant / 2 - 1, y + 3, level);
        }
    } else if (type == 2) {                            /* cloud + snow */
        cloud_d(c, 32, 33 + dy, level);
        for (int i = 0; i < 6; i++) {
            uint32_t ti = now - (uint32_t)(i % 5) * 100u;   /* stagger */
            int x = 20 + i * 5 +
                    (kso_sin32(ti / 500u + (uint32_t)i * 9u) * 2) / 127;
            int y = 44 + dy + (int)((ti / 200u + (uint32_t)i * 11u) % 12u);
            dpx(c, x, y, level);
            dpx(c, x + 1, y, level);
            dpx(c, x, y + 1, level);
        }
    } else {                                           /* storm bolt */
        cloud_d(c, 32, 33 + dy, level);
        if ((now / 200u) % 4u != 3u) {
            dline(c, 34, 42 + dy, 29, 50 + dy, level);
            dline(c, 29, 50 + dy, 33, 50 + dy, level);
            dline(c, 33, 50 + dy, 28, 58 + dy, level);
        }
    }
}

/* mini ~10 px glyph for a forecast slot, drawn through the inversion
   crossfade at `inv_level`; animation clock arrives pre-staggered. */
static void mini_glyph_c(kso_canvas_t *c, int cx, int cy, int type, uint32_t now,
                         int inv_level) {
    if (type == 0) {
        dfill_circle_c(c, cx, cy, 3, inv_level);
        for (int i = 0; i < 4; i++) {
            uint32_t a = now / 200u + (uint32_t)i * 8u;
            cpx(c, cx + (kso_sin32(a + 8u) * 5) / 127,
                   cy + (kso_sin32(a) * 5) / 127, inv_level);
        }
    } else {
        for (int j = -1; j <= 1; j++)
            for (int i = -4; i <= 4; i++)
                cpx(c, cx + i, cy + j, inv_level);
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++)
                if (dx * dx + dy * dy <= 4) {
                    cpx(c, cx - 2 + dx, cy - 2 + dy, inv_level);
                    cpx(c, cx + 2 + dx, cy - 2 + dy, inv_level);
                }
        if (type == 1) {                                /* rain drops */
            for (int i = 0; i < 2; i++) {
                int y = cy + 4 + (int)((now / 100u + (uint32_t)i * 5u) % 3u);
                cpx(c, cx - 2 + i * 4, y, inv_level);
            }
        } else if (type == 2) {                         /* snow flakes */
            for (int i = 0; i < 3; i++) {
                int y = cy + 4 + (int)((now / 200u + (uint32_t)i * 3u) % 3u);
                cpx(c, cx - 3 + i * 3, y, inv_level);
            }
        } else {                                       /* bolt blink */
            if ((now / 200u) % 4u != 3u) {
                cline(c, cx + 1, cy + 3, cx - 2, cy + 6, inv_level);
                cline(c, cx - 2, cy + 6, cx + 1, cy + 8, inv_level);
            }
        }
    }
}

/* Centered text through the inversion crossfade. */
static void draw_text_c(kso_canvas_t *c, int cx, int y, const char *text,
                        int inv_level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (cols[col] & (uint8_t)(1u << row))
                    cpx(c, x + col, y + row, inv_level);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t ct = now % WX_PERIOD_MS;
    int type = wx_type(now);
    int temp = 16 + (int)((now / WX_PERIOD_MS) % 9u) +
               (kso_sin32(now / 900u) * 2) / 127;

    kso_draw_text_centered(c, 32, 2, "NOW", true);
    if (ct >= 3900u) {
        /* ANTICIPATION: 100 ms before the change, the glyph dims (ease_in) */
        int p = (int)((ct - 3900u) * 256u / 100u);
        big_glyph_d(c, s, type, 0, 16 - ease_in(p) * 8 / 256);
    } else if (ct < 300u) {
        /* crossfade: the old glyph exits up 2 px with ease_in over 200 ms
           while the new glyph enters from 2 px below with ease_out over
           300 ms — dither density + position ease per spec */
        if (ct < 200u) {
            int p = (int)(ct * 256u / 200u);
            int e = ease_in(p);
            big_glyph_d(c, s, (type + 3) % 4, -2 * e / 256, 16 - e * 16 / 256);
        }
        int p = (int)(ct * 256u / 300u);
        int e = ease_out(p);
        big_glyph_d(c, s, type, 2 * (256 - e) / 256, e * 16 / 256);
    } else {
        big_glyph_d(c, s, type, 0, 16);
    }

    kso_draw_text_centered(c, 32, 64, "TEMP", true);
    char tb[4] = {
        (char)('0' + (temp / 10) % 10),
        (char)('0' + temp % 10),
        'C',
        '\0'
    };
    big_text_centered(c, 32, 76, tb, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t base = now / WX_PERIOD_MS;
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t cur = total % 4u;

    kso_draw_text_centered(c, 32, 2, "FORECAST", true);

    for (int i = 0; i < 4; i++) {
        int x0 = (i & 1) ? 32 : 1;
        int y0 = (i & 2) ? 44 : 13;
        /* inversion crossfade: eases over 200 ms after each keypress */
        int inv_level = ((uint32_t)i == cur) ? 16 : 0;
        if (s->last_press_ms != 0u && now >= s->last_press_ms &&
            now - s->last_press_ms < 200u && total > 0u) {
            int p = (int)((now - s->last_press_ms) * 256u / 200u);
            uint32_t prev_cur = (total - 1u) % 4u;
            if ((uint32_t)i == cur) inv_level = ease_out(p) * 16 / 256;
            else if ((uint32_t)i == prev_cur)
                inv_level = 16 - ease_out(p) * 16 / 256;
        }
        kso_round_rect(c, x0, y0, 31, 30, 4, true);
        if (inv_level > 0) dfill_round_rect(c, x0, y0, 31, 30, 4, inv_level);

        uint32_t h = hash8(base + 1u + (uint32_t)i * 77u);
        int wtype = (int)((base + 1u + (uint32_t)i) % 4u);
        int hi = 15 + (int)(h % 9u);
        int lo = hi - 4 - (int)((h >> 8) % 4u);

        /* slot animation clock staggered 100 ms per slot (capped 400 ms) */
        uint32_t ti = now - (uint32_t)i * 100u;
        mini_glyph_c(c, x0 + 15, y0 + 10, wtype, ti, inv_level);
        char hb[6] = {
            (char)('0' + (hi / 10) % 10),
            (char)('0' + hi % 10),
            '/',
            (char)('0' + (lo / 10) % 10),
            (char)('0' + lo % 10),
            '\0'
        };
        draw_text_c(c, x0 + 15, y0 + 21, hb, inv_level);
    }

    /* countdown bar to the next weather change — linear on purpose: it is
       time-remaining telemetry, not a move (restraint) */
    kso_draw_text(c, 2, 82, "NEXT", true);
    uint32_t frac = now % WX_PERIOD_MS;
    int fw = (int)(frac * 34u / WX_PERIOD_MS);
    kso_rect(c, 26, 82, 36, 8, true);
    if (fw > 0) kso_fill_rect(c, 27, 83, fw, 6, true);

    kso_draw_text(c, 2, 96, "WPM", true);
    draw_u32(c, 26, 96, s->wpm);

    kso_draw_marquee_centered(c, 0, 64, 118, "TODAY 19C RAIN LATER  ", now, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
