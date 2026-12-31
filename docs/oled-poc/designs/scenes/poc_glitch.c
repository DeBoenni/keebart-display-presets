// Animation: balanced
/*
 * PoC 8 — "Glitch Deck" (OLED 64x128, Sofle Choc Pro).
 *
 * Cyberpunk text-UI patterns, all deterministic from now_ms. Balanced mode:
 * ~10 fps while active so the scramble/slice glitches visibly fire, throttled
 * when idle.
 *
 * Left:  Bayer-4x4 dithered gradient header panel with the layer name knocked
 *        out as decode/scramble text (characters resolve from random glyphs in a
 *        looping reveal; during glitch windows even resolved chars flicker).
 *        Below: scrambled last-key "SIGNAL" box, dithered L/R keypress bars,
 *        modifier chips. Whole half gets displaced horizontal slices during
 *        glitch windows, a rolling tear line (one inverted scanline sweeping
 *        down every 50 ms) and a CRT scanline overlay (every 3rd row erased).
 * Right: progress ring around a keycap icon (arc fill = wpm/100, dotted
 *        remainder track), WPM digits, dithered-density WPM bar, scrambled
 *        last-key line. Same glitch slice + tear + scanline pass.
 */
#include "oled_canvas.h"

static const uint8_t BAYER4[4][4] = {
    { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
};

static const char GLYPHS[] = "!<>-_\\/[]{}#%&*$@:+=?;";

/* integer hash for deterministic pseudo-random glitch choices */
static uint32_t hash32(uint32_t a, uint32_t b) {
    uint32_t h = a * 2654435761u + b * 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

/* ordered-dither fill: `level` of 16 threshold steps lit */
static void dither_rect(kso_canvas_t *c, int x, int y, int w, int h, int level) {
    if (level <= 0 || w <= 0 || h <= 0) return;
    if (level > 16) level = 16;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if ((int)BAYER4[(y + j) & 3][(x + i) & 3] < level) {
                kso_px(c, x + i, y + j, true);
            }
        }
    }
}

/* vertical gradient dither: dense at the top of the rect, fading to empty */
static void dither_gradient_v(kso_canvas_t *c, int x, int y, int w, int h) {
    if (h <= 0) return;
    for (int j = 0; j < h; j++) {
        dither_rect(c, x, y + j, w, 1, (h - j) * 16 / h);
    }
}

/*
 * Decode/scramble text: chars past the reveal point are random glyphs; during
 * a glitch window some resolved chars flicker to glyphs too. invert=true knocks
 * the glyphs out of a dithered panel (dark text on dither).
 */
static void draw_scramble(kso_canvas_t *c, int x, int y, const char *text,
                          uint32_t now_ms, bool invert) {
    uint32_t tick = now_ms / 140u;
    int len = (int)strlen(text);
    if (len <= 0) return;
    int reveal = (int)(tick % (uint32_t)(len + 16));
    bool glitch = (hash32(tick / 6u, 0x6a17u) % 5u) == 0u;
    for (int i = 0; text[i] != '\0'; i++, x += 6) {
        if (x + 5 > (int)KSO_WIDTH - 1) break;
        char ch = text[i];
        if (i >= reveal || (glitch && (hash32((uint32_t)i, tick) % 3u) == 0u)) {
            ch = GLYPHS[hash32((uint32_t)i, tick) % (uint32_t)(sizeof(GLYPHS) - 1u)];
        }
        kso_draw_char(c, x, y, ch, !invert);
    }
}

/* displace one horizontal band of the framebuffer by dx pixels */
static void glitch_slice(kso_canvas_t *c, uint32_t seed) {
    int y0 = 6 + (int)(hash32(seed, 1u) % 110u);
    int h = 3 + (int)(hash32(seed, 2u) % 4u);
    int dx = (int)(hash32(seed, 3u) % 9u) - 4;
    if (dx == 0) dx = 2;
    if (y0 + h > (int)KSO_HEIGHT - 1) h = (int)KSO_HEIGHT - 1 - y0;
    if (dx > 0) {
        for (int yy = y0; yy < y0 + h; yy++) {
            for (int xx = (int)KSO_WIDTH - 1; xx >= 0; xx--) {
                bool v = kso_get_px(c, xx, yy);
                kso_px(c, xx, yy, false);
                if (v && xx + dx < (int)KSO_WIDTH) kso_px(c, xx + dx, yy, true);
            }
        }
    } else {
        for (int yy = y0; yy < y0 + h; yy++) {
            for (int xx = 0; xx < (int)KSO_WIDTH; xx++) {
                bool v = kso_get_px(c, xx, yy);
                kso_px(c, xx, yy, false);
                if (v && xx + dx >= 0) kso_px(c, xx + dx, yy, true);
            }
        }
    }
}

/* CRT overlay: erase every 3rd scanline across the whole half */
static void crt_scanlines(kso_canvas_t *c) {
    for (int y = 2; y < (int)KSO_HEIGHT; y += 3) {
        for (int x = 0; x < (int)KSO_WIDTH; x++) kso_px(c, x, y, false);
    }
}

/* Rolling tear line: one fully inverted scanline sweeping down the panel
 * (one row per 50 ms, full panel every 6400 ms), so any 300 ms window moves
 * it >= 6 rows and flips 64 framebuffer bytes. */
static void tear_line(kso_canvas_t *c, uint32_t now_ms) {
    int y = (int)((now_ms / 50u) % 128u);
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        kso_px(c, x, y, !kso_get_px(c, x, y));
    }
}

/* glitch pass: during ~1/4 of the 700 ms buckets, displace a random slice,
 * then the CRT scanlines and the fast rolling tear line */
static void glitch_pass(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t bucket = now_ms / 700u;
    if ((hash32(bucket, 0x6117u) % 4u) == 0u) {
        glitch_slice(c, bucket);
    }
    crt_scanlines(c);
    tear_line(c, now_ms);
}

/*
 * Progress ring: arc from 12 o'clock clockwise, `frac32` of 32 steps solid and
 * 2 px thick; the unfilled remainder is a dotted track. Integer sin/cos via
 * kso_sin32 (phase 0 = top, increasing = clockwise).
 */
static void progress_ring(kso_canvas_t *c, int cx, int cy, int r, int frac32) {
    if (frac32 < 0) frac32 = 0;
    if (frac32 > 32) frac32 = 32;
    for (int a = 0; a < 32; a++) {
        int px = cx + (kso_sin32((uint32_t)a) * r) / 127;
        int py = cy - (kso_sin32((uint32_t)(a + 8)) * r) / 127;
        if (a < frac32) {
            kso_px(c, px, py, true);
            kso_px(c, cx + (kso_sin32((uint32_t)a) * (r - 1)) / 127,
                      cy - (kso_sin32((uint32_t)(a + 8)) * (r - 1)) / 127, true);
        } else if ((a & 1) == 0) {
            kso_px(c, px, py, true);
        }
    }
}

static void mod_chips(kso_canvas_t *c, int y, uint8_t mods) {
    static const char *MLAB[4] = { "C", "S", "A", "G" };
    for (int i = 0; i < 4; i++) {
        int x = 2 + i * 15;
        uint8_t bit = (uint8_t)(1u << i);
        if (mods & bit) {
            kso_fill_rect(c, x, y, 12, 9, true);
            kso_draw_text_centered(c, x + 6, y + 1, MLAB[i], false);
        } else {
            kso_draw_text_centered(c, x + 6, y + 1, MLAB[i], true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "STANDBY";

    /* dithered gradient header panel with knocked-out decode text */
    dither_gradient_v(c, 0, 0, 64, 34);
    kso_rect(c, 0, 0, 64, 35, true);
    draw_scramble(c, 2, 6, lname, s->now_ms, true);   /* knocked out of dither */
    draw_scramble(c, 2, 19, key, s->now_ms, true);    /* knocked out of dither */

    /* scrambled last-key signal box */
    kso_draw_text(c, 2, 42, "SIGNAL", true);
    kso_rect(c, 2, 52, 60, 14, true);
    draw_scramble(c, 5, 55, key, s->now_ms, false);

    /* dithered keypress bars */
    int lw = s->left_presses > 48u ? 48 : (int)s->left_presses;
    int rw = s->right_presses > 48u ? 48 : (int)s->right_presses;
    kso_draw_text(c, 2, 74, "L", true);
    kso_rect(c, 12, 74, 50, 8, true);
    dither_rect(c, 13, 75, lw, 6, 16);
    kso_draw_text(c, 2, 88, "R", true);
    kso_rect(c, 12, 88, 50, 8, true);
    dither_rect(c, 13, 89, rw, 6, 16);

    mod_chips(c, 102, s->mods);

    glitch_pass(c, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *key = s->last_key[0] ? s->last_key : "STANDBY";
    int wpm = s->wpm > 100 ? 100 : (int)s->wpm;
    int frac = wpm * 32 / 100; /* 0..32 ring steps */

    kso_draw_text_centered(c, 32, 2, "ACTIVITY", true);

    /* progress ring around a keycap icon showing the last key */
    progress_ring(c, 32, 46, 20, frac);
    kso_round_rect(c, 24, 38, 16, 16, 3, true);
    char kc[2] = { s->last_key[0] ? s->last_key[0] : 'K', '\0' };
    kso_draw_text_centered(c, 32, 43, kc, true);

    /* WPM digits + dithered-density bar (dither level = wpm) */
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 72, n, true);
    kso_draw_text(c, 2, 84, "WPM", true);
    kso_rect(c, 2, 94, 60, 9, true);
    dither_rect(c, 3, 95, 58, 7, wpm * 16 / 100);

    /* scrambled last-key line */
    kso_hline(c, 2, 110, 60, true);
    kso_draw_text(c, 2, 116, "KEY", true);
    draw_scramble(c, 26, 116, key, s->now_ms, false);

    glitch_pass(c, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
