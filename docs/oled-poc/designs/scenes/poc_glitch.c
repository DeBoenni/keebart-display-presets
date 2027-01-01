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
 *
 * Motion: easing family is decelerate-first (ease_out) for the decode
 * reveal, the ring sweep-in and the bar ramps, symmetric (ease_in_out) for
 * the ring re-sweep, accelerate (ease_in) for the re-scramble exit.
 * HERO right = the progress ring: after each press the arc re-sweeps from
 *              0 to the WPM target ease-in-out over 400 ms, then holds;
 *              the dithered WPM bar ramps in 200 ms later (follow-through).
 * HERO left  = the decode text: each character resolves on its own
 *              100 ms stagger with ease-out spacing after a 300 ms
 *              scramble, holds 1600 ms, then re-scrambles right-to-left
 *              with ease-in spacing (exit) on a 400 ms tail.
 * SUPPORT    = L/R press bars (ease-out growth over 300 ms after a press),
 *              glitch slices, CRT scanlines, rolling tear (100 ms/row).
 * TEXTURE    = the dithered gradient header and dither-density bars.
 * All beats are multiples of 100 ms; hard slice cuts are the design's
 * glitch language, everything else eases.
 */
#include "oled_canvas.h"

static const uint8_t BAYER4[4][4] = {
    { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 }
};

static const char GLYPHS[] = "!<>-_\\/[]{}#%&*$@:+=?;";

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: reveals */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: exits */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: re-sweeps */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[y & 3][x & 3] < (uint8_t)level;
}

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
            if (dither_px(x + i, y + j, level)) {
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
 * Decode/scramble text (HERO left). Each character scrambles for 300 ms,
 * then resolves on its own 100 ms stagger with ease-out spacing (fast
 * early resolves, gentle late ones), holds 1600 ms, then re-scrambles
 * right-to-left with ease-in spacing over a 400 ms tail. During glitch
 * windows (700 ms buckets) even resolved chars flicker to glyphs.
 * invert=true knocks the glyphs out of a dithered panel.
 */
static void draw_scramble(kso_canvas_t *c, int x, int y, const char *text,
                          uint32_t now_ms, bool invert) {
    int len = (int)strlen(text);
    if (len <= 0) return;
    uint32_t span_ms = (uint32_t)len * 100u;
    uint32_t hold_end = 300u + span_ms + 1600u;
    uint32_t cycle = hold_end + 400u;
    uint32_t local = now_ms % cycle;
    uint32_t frame = now_ms / 100u;                 /* 100 ms scramble frame */
    bool glitch = (hash32(now_ms / 700u, 0x6a17u) % 5u) == 0u;
    for (int i = 0; text[i] != '\0'; i++, x += 6) {
        if (x + 5 > (int)KSO_WIDTH - 1) break;
        char ch = text[i];
        uint32_t resolve_at = 300u +
            (uint32_t)(ease_out(i * 256 / len) * (int)span_ms) / 256u;
        uint32_t scramble_at = hold_end +
            (uint32_t)(ease_in((len - 1 - i) * 256 / len) * 400) / 256u;
        bool resolved = local >= resolve_at && local < scramble_at;
        if (!resolved || (glitch && (hash32((uint32_t)i, frame) % 3u) == 0u)) {
            ch = GLYPHS[hash32((uint32_t)i, frame) % (uint32_t)(sizeof(GLYPHS) - 1u)];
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
 * (one row per 100 ms frame, full panel every 12800 ms), so any 300 ms
 * window moves it >= 3 rows and flips 64 framebuffer bytes. Continuous
 * loop, so it keeps linear motion, quantized to 100 ms frames. */
static void tear_line(kso_canvas_t *c, uint32_t now_ms) {
    int y = (int)((now_ms / 100u) % 128u);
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

/* ms since the last press, wrap-safe; huge when there never was one */
static uint32_t since_press_ms(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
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

    /* dithered keypress bars: widths grow ease-out over 300 ms after a
       press instead of jumping to the new count on one frame */
    uint32_t since = since_press_ms(s);
    int grow = since >= 300u ? 256 : ease_out((int)(since * 256u / 300u));
    int lw = s->left_presses > 48u ? 48 : (int)s->left_presses;
    int rw = s->right_presses > 48u ? 48 : (int)s->right_presses;
    lw = (lw * grow) / 256;
    rw = (rw * grow) / 256;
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
    uint32_t since = since_press_ms(s);

    kso_draw_text_centered(c, 32, 2, "ACTIVITY", true);

    /* Progress ring (HERO right): after each press the arc re-sweeps from
       0 to the WPM target ease-in-out over 400 ms, then holds. The keycap
       icon dips 1 px for the first 100 ms (anticipation) before the sweep. */
    int sweep = since >= 400u ? 256 : ease_in_out((int)(since * 256u / 400u));
    int shown = (frac * sweep) / 256;
    int cap_dy = since < 100u ? 1 : 0;               /* anticipation dip */
    progress_ring(c, 32, 46, 20, shown);
    kso_round_rect(c, 24, 38 + cap_dy, 16, 16, 3, true);
    char kc[2] = { s->last_key[0] ? s->last_key[0] : 'K', '\0' };
    kso_draw_text_centered(c, 32, 43 + cap_dy, kc, true);

    /* WPM digits + dithered-density bar; the bar ramps in over 200 ms
       starting one frame after the ring lands (follow-through) */
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 72, n, true);
    kso_draw_text(c, 2, 84, "WPM", true);
    kso_rect(c, 2, 94, 60, 9, true);
    int bar = wpm * 16 / 100;
    if (since < 600u) {
        int p = since <= 400u ? 0 : (int)((since - 400u) * 256u / 200u);
        bar = (bar * ease_out(p)) / 256;
    }
    dither_rect(c, 3, 95, 58, 7, bar);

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
