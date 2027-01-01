// Animation: always
/*
 * PoC — "Glyph Rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Matrix-style glyph rain, always on. Every pixel derives from now_ms alone:
 * no writable statics, no call counters, so one (state, now_ms) always paints
 * the identical frame, and the rain never throttles or sleeps.
 *
 * Both halves share one rain field: 8 streams at x = col*8 + 1. Each column
 * hashes out its own cycle length (2500..4000 ms, quantized to 100 ms), phase,
 * trail length (4..6 glyphs) and sway. The head row falls with ease_in
 * (gravity surge) across its cycle, entering above the top edge and exiting
 * below the bottom one. One rotating "lead" column is the single hero: its
 * head block is full-bright while the other heads are Bayer-dimmed, and the
 * lead handoff crossfades over 200 ms.
 *
 * Left:  rain + bottom WPM panel, bar fill width tracks wpm (0..150 -> 0..56 px).
 * Right: rain + bottom panel with big 2x-scaled WPM digits.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_in for the head fall (gravity), ease_out for the lead
 *   handoff crossfade, ease_in_out for the splash spread. All durations are
 *   multiples of 100 ms; motion is computed per frame from now_ms.
 *   Layers: HERO = the lead column's head block (exactly one per frame,
 *   rotating every 4000 ms with a 200 ms ease_out Bayer crossfade).
 *   SUPPORT = the other seven heads and their trails, staggered 100 ms per
 *   column (capped at 500 ms), falling on eased cycles with a 2 px sine arc
 *   sway. TEXTURE = trail glyphs Bayer-faded by distance, gather pixels and
 *   splash pixels. Anticipation: a gather pixel lights 1 frame (100 ms)
 *   before each head enters the top edge. Follow-through: splash pixels
 *   spread and Bayer-fade for 200 ms after each head exits the bottom.
 *   Restraint: the binary trail blink is removed — distance fade replaces
 *   it. One wow moment per 4000 ms lead rotation.
 */
#include "oled_canvas.h"

#define RAIN_COLS 8

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (gravity) */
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

/* Glyph identity for column col, k cells behind the head, 100 ms bucket t. */
static uint32_t glyph_hash(uint32_t col, uint32_t k, uint32_t t) {
    return mix32(0x5bd1e995u ^ (col * 11u) ^ (k * 131u) ^ (t * 7919u));
}

/* Glyph drawn through the Bayer dither at `level` (0..16). */
static void draw_char_d(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) dpx(c, x + col, y + row, level);
        }
    }
}

/* Glyph knocked out (pixels cleared) — for the inverted head block. */
static void draw_char_ko(kso_canvas_t *c, int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) kso_px(c, x + col, y + row, false);
        }
    }
}

/* Eased head row for a column at frame f: frames 0..1 are the "forming"
   pause above the screen, then the head falls 176 rows with ease_in
   (gravity surge) across the rest of the cycle. per is in 100 ms frames. */
static int head_y(int per, int phase_frames, int f) {
    int ff = (f + phase_frames) % per;
    if (ff < 0) ff += per;
    if (ff < 2) return -24;
    int p = (ff - 2) * 256 / (per - 2);
    if (p > 256) p = 256;
    return -24 + 176 * ease_in(p) / 256;
}

/* Head block dither level: the lead column is the single hero (16), the
   others are dimmed (12); the handoff crossfades with ease_out over 200 ms. */
static int head_level(int col, int lead, int prev_lead, uint32_t lt) {
    int cur = col == lead ? 16 : 12;
    if (lt >= 200u || lead == prev_lead) return cur;
    int old = col == prev_lead ? 16 : 12;
    return old + (cur - old) * ease_out((int)(lt * 256u / 200u)) / 256;
}

/* Shared rain field: one falling stream per column. */
static void glyph_rain(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t bucket = now / 100u;            /* glyph identities re-roll */
    int lead = (int)((now / 4000u) % 8u);
    int prev_lead = (int)(((now / 4000u) + 7u) % 8u);
    uint32_t lt = now % 4000u;
    for (int col = 0; col < RAIN_COLS; col++) {
        uint32_t h = col_hash((uint32_t)col);
        int per = 25 + (int)(h % 16u);       /* 25..40 frames = 2500..4000 ms */
        int phase_frames = (int)((h >> 8) % (uint32_t)per);
        int tail = 4 + (int)((h >> 16) % 3u);     /* 4..6 trailing glyphs */
        int x = col * 8 + 1;
        uint32_t t = now - (uint32_t)(col % 5) * 100u;   /* 100 ms stagger */
        int f = (int)((t / 100u) % (uint32_t)per);
        int hy = head_y(per, phase_frames, f);
        int hy_prev = head_y(per, phase_frames, f - 1);
        /* arc: 2 px sine sway on the head x */
        int hx = x + (kso_sin32((uint32_t)(f * 2) + (uint32_t)col * 3u) * 2) / 127;

        /* ANTICIPATION: a gather pixel lights 1 frame before the head
           enters the top edge */
        if (hy < -8 && head_y(per, phase_frames, f + 1) >= -8)
            dpx(c, hx, 0, 10);

        /* head block with an inverted glyph */
        if (hy > -9 && hy < 128) {
            int level = head_level(col, lead, prev_lead, lt);
            for (int yy = hy - 1; yy <= hy + 7; yy++)
                for (int xx = hx - 1; xx <= hx + 5; xx++)
                    dpx(c, xx, yy, level);
            draw_char_ko(c, hx, hy,
                         RAIN_SET[glyph_hash((uint32_t)col, 0u, bucket) % RAIN_N]);
        }

        /* FOLLOW-THROUGH: splash pixels spread (ease_in_out) and Bayer-fade
           for 200 ms after the head exits the bottom edge */
        if (hy >= 129) {
            int since = 0;
            if (hy_prev < 129) since = 1;
            else if (head_y(per, phase_frames, f - 2) < 129) since = 2;
            if (since >= 1 && since <= 2) {
                int level = since == 1 ? 12 : 6;
                int spread = 1 + ease_in_out(since * 128) * 2 / 256;
                dpx(c, hx - spread, 126, level);
                dpx(c, hx + spread, 126, level);
                dpx(c, hx, 125, level);
            }
        }

        /* trail behind (above) the head, Bayer-faded by distance */
        for (int k = 1; k <= tail; k++) {
            int gy = hy - 8 * k;
            if (gy + 6 < 0) break;                 /* rest of trail is off-screen */
            draw_char_d(c, x, gy,
                        RAIN_SET[glyph_hash((uint32_t)col, (uint32_t)k, bucket) % RAIN_N],
                        16 - 3 * k);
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

/* Bottom WPM panel: bar fill width tracks wpm. Panel holds still (anchor). */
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
