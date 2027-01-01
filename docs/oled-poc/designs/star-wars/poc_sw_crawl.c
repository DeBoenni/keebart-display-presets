// Animation: always
/*
 * PoC 225 — "Opening Crawl" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: an original space-opera serial intro, deterministic from the
 * state snapshot. Five session-report lines rise from the bottom edge and
 * converge on a vanishing point at y=20. Higher WPM advances the crawl
 * faster; all artwork and wording are original geometric homage material.
 *
 * Left:  twinkling stars behind EPISODE (layer + 1), layer_name, a rebel-cell
 *        WPM report, and the session key total. Perspective narrows each line;
 *        row step 1 -> 2 -> 3 drops intervening rows, then ordered hash
 *        dither fades the farthest lines into the vanishing-point glint.
 * Right: a fixed intro card with an "A LONG TIME AGO" marquee, a small
 *        starfield, an original 11x11 signal-star mask, and a
 *        sine-driven blinking cursor block.
 *
 * Motion: the crawl itself is linear by design (constant-velocity perspective
 * scroll is physically correct for approaching text). Hero = the crawl lines
 * converging on the vanishing point. Support = vanishing glint pulse (ease-
 * out sine swell, 200ms attack / 300ms decay). Texture = starfield twinkle.
 * Far-line fade upgraded from hash dither to proper 4x4 Bayer ordered dither
 * for smoother tonal falloff into the horizon. All durations 100ms-quantized.
 */
#include "oled_canvas.h"

#define CRAWL_LINES 5
#define CRAWL_LINE_CAP 33
#define CRAWL_VANISH_Y 20
#define CRAWL_BOTTOM_Y 128
#define CRAWL_SPACING_Q (24 * 4)
#define CRAWL_CYCLE_Q (CRAWL_LINES * CRAWL_SPACING_Q)
#define GLINT_ATTACK_MS 200u
#define GLINT_DECAY_MS  300u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Eight deterministic pseudo-random bits; salts decorrelate x, y and phase. */
static uint32_t sw_hash(uint32_t i, uint32_t salt) {
    return ((i + salt * 101u) * 2654435761u + 97u) >> 24;
}

/* Bounded append helpers: never write past cap-1, always terminate. */
static int put_ch(char *dst, int cap, int at, char ch) {
    if (at < cap - 1) dst[at++] = ch;
    dst[at] = '\0';
    return at;
}

static int put_str(char *dst, int cap, int at, const char *src) {
    while (*src != '\0') at = put_ch(dst, cap, at, *src++);
    return at;
}

static int put_u32(char *dst, int cap, int at, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) return put_ch(dst, cap, at, '0');
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0) at = put_ch(dst, cap, at, tmp[--n]);
    return at;
}

static void build_crawl_lines(const kso_state_t *s,
                              char lines[CRAWL_LINES][CRAWL_LINE_CAP]) {
    uint32_t total = s->left_presses + s->right_presses;
    int at = 0;
    if (total < s->left_presses) total = UINT32_MAX;  /* saturate on wrap */

    at = put_str(lines[0], CRAWL_LINE_CAP, at, "EPISODE ");
    at = put_u32(lines[0], CRAWL_LINE_CAP, at, (uint32_t)s->layer + 1u);

    at = put_str(lines[1], CRAWL_LINE_CAP, 0,
                 s->layer_name[0] ? s->layer_name : "BASE");

    at = put_str(lines[2], CRAWL_LINE_CAP, 0, "WPM REBEL");
    at = put_str(lines[3], CRAWL_LINE_CAP, 0, "CELLS AT ");
    at = put_u32(lines[3], CRAWL_LINE_CAP, at, s->wpm);

    at = put_str(lines[4], CRAWL_LINE_CAP, 0, "KEYS ");
    at = put_u32(lines[4], CRAWL_LINE_CAP, at, total);
}

/* Fixed stars with sine twinkle; a few bright stars grow a four-pixel glint. */
static void starfield(kso_canvas_t *c, uint32_t now_ms, uint32_t salt, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t h = sw_hash((uint32_t)i, salt);
        int x = (int)(sw_hash((uint32_t)i, salt + 1u) & 63u);
        int y = (int)(sw_hash((uint32_t)i, salt + 2u) & 127u);
        int light = kso_sin32(now_ms / 170u + sw_hash((uint32_t)i, salt + 3u));
        if (light < -82 && (h & 3u) != 0u) continue;
        kso_px(c, x, y, true);
        if (light > 112 && (h & 1u) != 0u) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* Project one 5x7 text line into the crawl's widening trapezoid. Horizontal
 * sampling narrows with depth. The vertical source-row step rises from one
 * to two to three, dropping intervening rows as the line nears the horizon. */
static void crawl_text(kso_canvas_t *c, const char *text, int y) {
    if (y < CRAWL_VANISH_Y || y >= CRAWL_BOTTOM_Y || text[0] == '\0') return;

    int source_w = kso_text_width(text);
    int depth_y = y - CRAWL_VANISH_Y;
    int scale = 24 + depth_y * 104 / (CRAWL_BOTTOM_Y - CRAWL_VANISH_Y);
    int draw_w = source_w * scale / 128;
    int trap_w = 8 + depth_y * 56 / (CRAWL_BOTTOM_Y - CRAWL_VANISH_Y);
    if (draw_w > trap_w) draw_w = trap_w;
    if (draw_w < 1) draw_w = 1;
    int x0 = 32 - draw_w / 2;

    int row_step = 1;
    if (y < 96) row_step = 2;       /* every second source row survives */
    if (y < 64) row_step = 3;       /* then only every third source row */
    int rows = (7 + row_step - 1) / row_step;

    for (int dy = 0; dy < rows; dy++) {
        int source_row = dy * row_step;
        for (int dx = 0; dx < draw_w; dx++) {
            int x = x0 + dx;
            if (x < 0 || x >= (int)KSO_WIDTH) continue;
            /* Endpoint interpolation keeps the first and last glyph in view. */
            int source_x = draw_w > 1 ? dx * (source_w - 1) / (draw_w - 1)
                                      : source_w / 2;
            int char_index = source_x / 6;
            int col = source_x % 6;
            if (col == 5) continue;  /* font's sixth-pixel advance gap */

            unsigned char u = (unsigned char)text[char_index];
            if (u < 32u || u > 126u) u = '?';
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            if ((bits & (uint8_t)(1u << source_row)) == 0u) continue;

            /* Spatial 1-bit fade via 4x4 Bayer ordered dither: smoother tonal
             * falloff than hash dither as lines approach the horizon. */
            if (y < 48) {
                int opacity = 16 - (depth_y * 16) / 28;
                if (opacity < 0) opacity = 0;
                if (!dither_px(x, y + dy, opacity)) continue;
            }
            kso_px(c, x, y + dy, true);
        }
    }
}

static uint32_t crawl_distance_q(const kso_state_t *s) {
    /* Quarter-pixels per second: 6 px/s at rest, faster with typing WPM. */
    uint32_t speed_q = 24u + (uint32_t)s->wpm / 2u;
    uint32_t seconds = s->now_ms / 1000u;
    uint32_t millis = s->now_ms % 1000u;
    uint32_t distance = seconds * speed_q + millis * speed_q / 1000u;
    return distance % (uint32_t)CRAWL_CYCLE_Q;
}

/* Vanishing-point glint with eased pulse: 200ms ease-out attack, 300ms
 * decay — a slow swell rather than a binary blink. Support layer. */
static void vanishing_glint(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t cycle = GLINT_ATTACK_MS + GLINT_DECAY_MS;
    uint32_t t = now_ms % cycle;
    int brightness;
    if (t < GLINT_ATTACK_MS) {
        brightness = ease_out((int)(t * 256u / GLINT_ATTACK_MS));
    } else {
        brightness = 256 - ease_out((int)((t - GLINT_ATTACK_MS) * 256u / GLINT_DECAY_MS));
    }
    kso_px(c, 32, CRAWL_VANISH_Y, true);
    if (brightness > 180) {
        kso_px(c, 31, CRAWL_VANISH_Y, true);
        kso_px(c, 33, CRAWL_VANISH_Y, true);
        kso_px(c, 32, CRAWL_VANISH_Y - 1, true);
        kso_px(c, 32, CRAWL_VANISH_Y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    char lines[CRAWL_LINES][CRAWL_LINE_CAP];
    build_crawl_lines(s, lines);
    starfield(c, s->now_ms, 3u, 30);
    vanishing_glint(c, s->now_ms);

    uint32_t travel = crawl_distance_q(s);
    for (int i = 0; i < CRAWL_LINES; i++) {
        uint32_t offset = (uint32_t)(CRAWL_LINES - 1 - i) * CRAWL_SPACING_Q;
        uint32_t position = (travel + offset) % (uint32_t)CRAWL_CYCLE_Q;
        int y = CRAWL_BOTTOM_Y - (int)(position / 4u);
        crawl_text(c, lines[i], y);
    }
}

/* Original 11x11 signal star, row-major MSB-first 1bpp (two bytes per row).
 * A geometric broadcast sparkle, not a film emblem or character sprite. */
static const uint8_t INTRO_STAR[22] = {
    0x04, 0x00, 0x04, 0x00, 0x24, 0x80, 0x16, 0x00,
    0x0E, 0x00, 0xFF, 0xE0, 0x0E, 0x00, 0x16, 0x00,
    0x24, 0x80, 0x04, 0x00, 0x04, 0x00
};

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    starfield(c, s->now_ms, 47u, 22);
    kso_draw_text_centered(c, 32, 3, "INCOMING", true);
    kso_hline(c, 8, 13, 48, true);

    /* Clear a clean card out of the starfield, then ink its rounded border. */
    kso_fill_rect(c, 5, 23, 54, 88, false);
    kso_round_rect(c, 4, 22, 56, 90, 5, true);
    kso_draw_marquee_centered(c, 8, 48, 31, "A LONG TIME AGO", s->now_ms, true);
    kso_hline(c, 12, 43, 40, true);

    kso_blit_mask(c, 27, 50, 11, 11, INTRO_STAR, true);
    kso_draw_text_centered(c, 32, 67, "KEEBART", true);
    kso_draw_text_centered(c, 32, 79, "SAGA", true);
    kso_draw_text_centered(c, 32, 91, "SESSION", true);

    kso_draw_text(c, 8, 102, "> READY", true);
    if (kso_sin32(s->now_ms / 80u) >= 0) {
        kso_fill_rect(c, 52, 102, 5, 7, true);
    }
    kso_draw_text_centered(c, 32, 119, "LINK OK", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
