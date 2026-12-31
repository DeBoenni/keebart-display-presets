// Animation: always
/*
 * PoC — "Glyph Rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Matrix-style glyph rain, always on. Every pixel derives from now_ms alone:
 * no writable statics, no call counters, so one (state, now_ms) always paints
 * the identical frame, and the rain never throttles or sleeps.
 *
 * Both halves share one rain field: 8 streams at x = col*8 + 1. Each column
 * hashes out its own drop speed (14..23 ms per pixel), phase, trail length
 * (4..6 glyphs) and whether its last trail glyph blinks. The head row
 *     hy = (phase*17 + now_ms/(14+speed)) % 176 - 24
 * cycles over 176 rows, so streams slide smoothly downward through all 128
 * rows, entering above the top edge and exiting below the bottom one. The
 * head glyph rides a bright filled block (drawn inverted); every trail glyph
 * at hy - 8*k re-rolls its identity each 90 ms bucket from hash(col, k, t).
 *
 * Left:  rain + bottom WPM panel, bar fill width tracks wpm (0..150 -> 0..56 px).
 * Right: rain + bottom panel with big 2x-scaled WPM digits.
 */
#include "oled_canvas.h"

#define RAIN_COLS 8

/* Glyph pool: letters, digits, symbols. */
static const char RAIN_SET[] = "AKMSEXZ@#$%&*+=/\\<>?0123456789kmswz";
#define RAIN_N (sizeof(RAIN_SET) - 1u)

/* 32-bit integer avalanche; no tables, no floats. */
static uint32_t mix32(uint32_t n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    n ^= n >> 13;
    return n;
}

/* Per-column stream parameters come from one hash of the column index. */
static uint32_t col_hash(uint32_t col) {
    return mix32(col * 2654435761u + 0x9e3779b9u);
}

/* Glyph identity for column col, k cells behind the head, 90 ms bucket t. */
static uint32_t glyph_hash(uint32_t col, uint32_t k, uint32_t t) {
    return mix32(0x5bd1e995u ^ (col * 11u) ^ (k * 131u) ^ (t * 7919u));
}

/* Shared rain field: one falling stream per column. */
static void glyph_rain(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t bucket = s->now_ms / 90u;            /* glyph identities re-roll */
    bool blink_on = ((s->now_ms / 180u) & 1u) != 0u;
    for (int col = 0; col < RAIN_COLS; col++) {
        uint32_t h = col_hash((uint32_t)col);
        uint32_t speed = 14u + h % 10u;           /* 14..23 ms per pixel step */
        uint32_t phase = (h >> 8) % 176u;
        int tail = 4 + (int)((h >> 16) % 3u);     /* 4..6 trailing glyphs */
        bool blinks = ((h >> 20) & 1u) != 0u;
        int x = col * 8 + 1;
        int hy = (int)(((phase * 17u) + s->now_ms / speed) % 176u) - 24;

        /* bright head block with an inverted glyph */
        if (hy <= 127) {
            kso_fill_rect(c, x - 1, hy - 1, 7, 9, true);
            kso_draw_char(c, x, hy,
                          RAIN_SET[glyph_hash((uint32_t)col, 0u, bucket) % RAIN_N],
                          false);
        }
        /* trail behind (above) the head */
        for (int k = 1; k <= tail; k++) {
            int gy = hy - 8 * k;
            if (gy + 6 < 0) break;                 /* rest of trail is off-screen */
            if (k == tail && blinks && blink_on) continue;
            kso_draw_char(c, x, gy,
                          RAIN_SET[glyph_hash((uint32_t)col, (uint32_t)k, bucket) % RAIN_N],
                          true);
        }
    }
}

/* 2x scaled 5x7 glyph: every font pixel becomes a 2x2 block. */
static void draw_char_2x(kso_canvas_t *c, int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* Bottom WPM panel: bar fill width tracks wpm. */
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    glyph_rain(c, s);

    kso_fill_rect(c, 0, 110, 64, 18, false);       /* panel knockout */
    kso_rect(c, 0, 110, 64, 18, true);
    kso_draw_text(c, 3, 113, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 26, 113, n, true);
    int v = (int)s->wpm;
    if (v > 150) v = 150;
    int w = v * 56 / 150;                         /* 0..56 px of fill */
    kso_rect(c, 3, 121, 58, 5, true);
    if (w > 0) kso_fill_rect(c, 4, 122, w, 3, true);
}

/* Bottom panel with big 2x WPM digits, no leading zeros. */
static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    glyph_rain(c, s);

    kso_fill_rect(c, 0, 98, 64, 30, false);        /* panel knockout */
    kso_rect(c, 0, 98, 64, 30, true);
    kso_draw_text_centered(c, 32, 101, "WPM", true);
    int v = (int)s->wpm;
    char d[3] = {
        (char)('0' + (v / 100) % 10),
        (char)('0' + (v / 10) % 10),
        (char)('0' + v % 10)
    };
    int start = v >= 100 ? 0 : (v >= 10 ? 1 : 2);
    int nd = 3 - start;
    int width = nd * 10 + (nd - 1) * 2;           /* 2x cells with 2 px gaps */
    int x0 = 32 - width / 2;
    for (int i = 0; i < nd; i++) {
        draw_char_2x(c, x0 + i * 12, 110, d[start + i]);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
