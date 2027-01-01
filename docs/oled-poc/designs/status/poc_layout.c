// Animation: balanced
/*
 * PoC 76 — "Layout" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the indicator performs one-shot eased beats on layer and
 * key changes, then holds still. The legend takes the one-glyph-per-key idea
 * from TurtleAnimations interactive/keyboard_fireworks.py and fixes it into
 * a 10/9/7 QWERTY grid; the right half is a 4-row layer stack diagram.
 *
 * Left:  big layer name (2x, marquee when too long) + QWERTY legend rows.
 * Right: 4-row layer stack diagram with the active row inverted + layer number.
 *
 * Motion: ease-out family for every entrance; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the active stack row — on each layer change it dips 1 px
 *                  for 100 ms (anticipation), then its fill wipes left-to-
 *                  right on an ease-out over 300 ms.
 *         Support: the big layer name and L<n> token slide up 2-3 px with a
 *                  Bayer fade over 200-300 ms; the QWERTY legend rows fade
 *                  in on a 100 ms stagger (top-to-bottom, 500 ms cap); the
 *                  KEY line Bayer-fades in 100 ms after a key change
 *                  (follow-through).
 *         Texture: none — the layout holds still between changes.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define LY_DIP_MS    100u
#define LY_WIPE_MS   300u
#define LY_SLIDE_MS  200u
#define LY_FADE_MS   200u
#define LY_STAGGER_MS 100u
#define LY_ROW_FADE_MS 200u

static const char *const LAYER_TAGS[4] = { "BASE", "NAV", "SYM", "FN" };

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

static void draw_text_fade_centered(kso_canvas_t *c, int cx, int y,
                                    const char *text, int level) {
    draw_text_fade(c, cx - kso_text_width(text) / 2, y, text, level);
}

/* Decimal text for v without leading zeros; returns the length. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* One 5x7 glyph at 2x; level 0..16 gates every pixel through the dither. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        int px = x + col * 2 + sx;
                        int py = y + row * 2 + sy;
                        if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                    }
                }
            }
        }
    }
}

/* 2x text centered on cx; the 2x width is exactly 2 * kso_text_width(text). */
static void big_text(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) big_glyph(c, x + i * 12, y, text[i], level);
}

/* Layer-change clock shared by both halves. */
static struct {
    uint8_t layer;
    uint32_t ms;
    uint8_t primed;
} lay;

/* Key-change clock for the KEY line follow-through. */
static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    if (lay.primed == 0u || lay.layer != s->layer) {
        lay.layer = s->layer;
        lay.ms = s->now_ms;
        lay.primed = 1u;
    }
    uint32_t age = s->now_ms - lay.ms;

    kso_draw_text_centered(c, 32, 2, "LAYER", true);
    kso_hline(c, 2, 11, 60, true);

    /* Big layer name: 100 ms dip (anticipation), then slides up 2 px with a
     * Bayer fade over 200 ms. */
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    int dy = 0, level = 16;
    if (age < LY_DIP_MS) {
        dy = 1;
        level = 16;
    } else if (age < LY_DIP_MS + LY_SLIDE_MS) {
        int p = ease_out((int)((age - LY_DIP_MS) * 256u / LY_SLIDE_MS));
        dy = ((256 - p) * 2) / 256;
        level = (p * 16) / 256;
    }
    if (kso_text_width(nm) <= 60) {
        big_text(c, 32, 18 + dy, nm, level);
    } else {
        /* too long for 2x: scroll it in a frame instead */
        kso_rect(c, 1, 16, 62, 15, true);
        kso_draw_marquee_centered(c, 3, 58, 19, nm, s->now_ms, true);
    }

    /* QWERTY legend: 10 / 9 / 7 letter rows inside a frame. Rows fade in on
     * a 100 ms stagger (top-to-bottom) after each layer change. */
    kso_draw_text_centered(c, 32, 38, "QWERTY", true);
    kso_rect(c, 1, 47, 62, 40, true);
    static const char *const ROWS[3] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
    for (int j = 0; j < 3; j++) {
        int y = 53 + j * 12;
        uint32_t start = LY_DIP_MS + (uint32_t)j * LY_STAGGER_MS;
        if (age >= start + LY_ROW_FADE_MS) {
            kso_draw_text_centered(c, 32, y, ROWS[j], true);
        } else if (age >= start) {
            int p = ease_out((int)((age - start) * 256u / LY_ROW_FADE_MS));
            draw_text_fade_centered(c, 32, y, ROWS[j], (p * 16) / 256);
        }
    }

    kso_hline(c, 2, 96, 60, true);
    char num[12];
    fmt_u32(num, s->layer);
    kso_draw_text(c, 2, 104, "LAYER", true);
    kso_draw_text(c, 40, 104, num, true);

    /* KEY line: Bayer-fades in 100 ms after a key change (follow-through). */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    kso_draw_text(c, 2, 116, "KEY", true);
    const char *key = s->last_key[0] ? s->last_key : "-";
    if (kage < LY_DIP_MS && key_trk.prev[0] != '\0') {
        kso_draw_text(c, 26, 116, key_trk.prev, true);
    } else if (kage < LY_DIP_MS + LY_FADE_MS) {
        int p = ease_out((int)((kage - LY_DIP_MS) * 256u / LY_FADE_MS));
        draw_text_fade(c, 26, 116, key, (p * 16) / 256);
    } else {
        kso_draw_text(c, 26, 116, key, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = lay.primed ? s->now_ms - lay.ms : 1000u;

    kso_draw_text_centered(c, 32, 2, "STACK", true);
    kso_hline(c, 2, 11, 60, true);

    /* 4-row layer diagram; the active row's fill wipes left-to-right on an
     * ease-out over 300 ms after a 100 ms dip (hero). */
    for (int i = 0; i < 4; i++) {
        int y = 16 + i * 17;
        bool active = (int)s->layer == i;
        if (active) {
            int frac = 256;
            int dy = 0;
            if (age < LY_DIP_MS) { frac = 0; dy = 1; }
            else if (age < LY_DIP_MS + LY_WIPE_MS) {
                frac = ease_out((int)((age - LY_DIP_MS) * 256u / LY_WIPE_MS));
            }
            if (frac <= 0) {
                kso_round_rect(c, 2, y + dy, 60, 14, 3, true);
                kso_draw_char(c, 8, y + dy + 4, (char)('0' + i), true);
                kso_draw_text(c, 18, y + dy + 4, LAYER_TAGS[i], true);
            } else if (frac >= 256) {
                kso_fill_round_rect(c, 2, y, 60, 14, 3, true);
                kso_draw_char(c, 8, y + 4, (char)('0' + i), false);
                kso_draw_text(c, 18, y + 4, LAYER_TAGS[i], false);
            } else {
                kso_round_rect(c, 2, y, 60, 14, 3, true);
                kso_fill_rect(c, 2, y, (60 * frac) / 256, 14, true);
                kso_draw_char(c, 8, y + 4, (char)('0' + i), true);
                kso_draw_text(c, 18, y + 4, LAYER_TAGS[i], true);
            }
        } else {
            kso_round_rect(c, 2, y, 60, 14, 3, true);
            kso_draw_char(c, 8, y + 4, (char)('0' + i), true);
            kso_draw_text(c, 18, y + 4, LAYER_TAGS[i], true);
        }
    }

    kso_hline(c, 2, 88, 60, true);
    /* Big L<n> token: slides up 3 px with a Bayer fade over 300 ms. */
    char buf[6];
    buf[0] = 'L';
    fmt_u32(buf + 1, s->layer);
    int dy = 0, level = 16;
    if (age < LY_WIPE_MS) {
        int p = ease_out((int)(age * 256u / LY_WIPE_MS));
        dy = ((256 - p) * 3) / 256;
        level = (p * 16) / 256;
    }
    big_text(c, 32, 96 + dy, buf, level);
    kso_draw_text_centered(c, 32, 118, "ACTIVE ROW", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
