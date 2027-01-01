// Animation: always
/*
 * PoC 306 — "Marching Invaders" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the formation marches on a triangle wave of +-6 px taken from
 * now_ms / 400, in eight steps each way, and drops one rank of three pixels every
 * nine seconds. Three bombs fall on their own modulo tracks, so they are spaced
 * unevenly without any stored state. Every pixel is a pure function of now_ms.
 *
 * Left:  starfield, two rows of four 8x6 sprites, three falling bombs, dotted floor.
 * Right: player triangle, rising bullet column, three notched shields, score, WPM.
 *
 * Motion: the march leg eases with ease_in_out (decelerate into each edge =
 *   anticipation of the turn), rank drops settle with ease_out over 100 ms,
 *   and bombs fall on gravity arcs (ease_in). Hero = formation, support =
 *   bombs + bullet, texture = Bayer-dithered star twinkle + dotted floor.
 *   All rates and durations quantized to 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (rank drops, settles). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; accelerate away (gravity falls). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256]; symmetric ease (march legs, direction changes). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256 + 8));   /* cos: 127 -> -127 */
    return 128 - (c * 128) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define INV_W 8
#define INV_H 6
#define MARCH_MS 400u
#define DROP_MS 9000u
#define BOMB_TOP 46
#define BOMB_SPAN 44

static const uint8_t INVADER_A[6] = { 0x18, 0x3C, 0x7E, 0xDB, 0xFF, 0xA5 };
static const uint8_t INVADER_B[6] = { 0x24, 0x18, 0x3C, 0x5A, 0xFF, 0x81 };
static const uint8_t STARS[6][2] = { { 6, 4 }, { 19, 9 }, { 33, 3 }, { 47, 8 }, { 57, 5 }, { 26, 12 } };

/* A 2x scaled font glyph, ten by fourteen pixels. */
static void glyph2x(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned)(unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
        }
    }
}

/* Fixed-width three digit readout. */
static void digits3(char *out, unsigned value) {
    if (value > 999u) value = 999u;
    out[0] = (char)('0' + value / 100u);
    out[1] = (char)('0' + (value / 10u) % 10u);
    out[2] = (char)('0' + value % 10u);
    out[3] = 0;
}

static void draw_stars(kso_canvas_t *c, uint32_t t) {
    for (int i = 0; i < 6; i++) {
        /* Bayer-dithered twinkle: density breathes per star (texture layer) */
        int lvl = 8 + kso_sin32(t / 300u + (uint32_t)i * 5u) * 8 / 127;
        int x = STARS[i][0];
        int y = STARS[i][1];
        dither_px(c, x, y, lvl);
        if (lvl > 10) {
            dither_px(c, x - 1, y, lvl - 4);
            dither_px(c, x + 1, y, lvl - 4);
        }
    }
}

static void draw_floor(kso_canvas_t *c, uint32_t t) {
    int phase = (int)((t / 200u) & 3u);
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        if (((x + phase) & 3) == 0) kso_px(c, x, 100, true);
        if (((x + phase + 2) & 3) == 0) kso_px(c, x, 104, true);
    }
    kso_hline(c, 0, 112, (int)KSO_WIDTH, true);
    for (int i = 0; i < 9; i++) {                            /* tufts on the ground band */
        int gx = 3 + i * 7 + (int)((t / 900u + (uint32_t)i) & 1u);
        kso_vline(c, gx, 114, 2 + (i & 3), true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    /* eased march: ease_in_out per leg decelerates into each edge, so the
       direction change anticipates itself instead of snapping */
    uint32_t leg = t / MARCH_MS;
    int u = (int)((t % MARCH_MS) * 256u / MARCH_MS);
    int e = ease_in_out(u);
    int off = (leg & 1u) ? 6 - 12 * e / 256 : -6 + 12 * e / 256;   /* -6 .. +6 px */
    /* rank drop settles over 100 ms after each 9 s boundary (ease_out) */
    uint32_t dph = t % DROP_MS;
    uint32_t drank = (t / DROP_MS) & 3u;
    int drop = (int)drank * 3;
    if (dph < 100u) {
        int prev = (int)((drank + 3u) & 3u) * 3;
        drop = prev + (drop - prev) * ease_out((int)(dph * 256u / 100u)) / 256;
    }

    draw_stars(c, t);
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 4; col++) {
            int x = 10 + col * 12 + off;
            int y = 14 + row * 12 + drop;
            kso_blit_mask(c, x, y, INV_W, INV_H, row ? INVADER_B : INVADER_A, true);
        }
    }
    for (int i = 0; i < 3; i++) {                            /* three independent drops */
        int bx = 16 + i * 16 + (int)((t / 700u + (uint32_t)i) & 3u) - 1;
        /* gravity arc: the fall accelerates (ease_in); 9 px per 100 ms */
        int fph = (int)(((t / 100u) * 9u + (uint32_t)i * 23u) % (uint32_t)BOMB_SPAN);
        int by = BOMB_TOP + BOMB_SPAN * ease_in(fph * 256 / BOMB_SPAN) / 256;
        kso_vline(c, bx, by, 3, true);
        kso_px(c, bx - 1, by + 3, true);
        kso_px(c, bx + 1, by + 3, true);
    }
    draw_floor(c, t);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    char score[4];
    char wpm[3];
    digits3(score, (t / 120u + s->left_presses + s->right_presses) % 1000u);
    wpm[0] = (char)('0' + (s->wpm / 10u) % 10u);
    wpm[1] = (char)('0' + s->wpm % 10u);
    wpm[2] = 0;

    kso_fill_round_rect(c, 2, 2, 60, 11, 3, true);
    kso_draw_text(c, 4, 4, "INVADERS", false);
    kso_draw_text(c, 2, 18, "SCORE", true);
    kso_draw_text(c, 38, 18, "WPM", true);
    glyph2x(c, 3, 26, score[0]);
    glyph2x(c, 13, 26, score[1]);
    glyph2x(c, 23, 26, score[2]);
    glyph2x(c, 38, 26, wpm[0]);
    glyph2x(c, 48, 26, wpm[1]);

    for (int i = 0; i < 3; i++) {                            /* notched shields */
        int sx = 6 + i * 19;
        kso_fill_round_rect(c, sx, 68, 12, 9, 3, true);
        kso_fill_rect(c, sx + 4, 73, 4, 4, false);
    }

    int ship = 32 + kso_sin32(t / 500u) * 10 / 127;           /* the gun sways */
    int by = 108 - (int)(((t / 100u) * 11u) % 92u);           /* 11 px per 100 ms */
    kso_vline(c, ship, by, 4, true);                          /* rising bullet column */
    for (int k = 1; k <= 4; k++) kso_px(c, ship, by + 4 + k * 2, true);
    for (int r = 0; r < 6; r++) kso_hline(c, ship - 1 - r, 112 + r, 3 + r * 2, true);
    kso_hline(c, 4, 121, 56, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
