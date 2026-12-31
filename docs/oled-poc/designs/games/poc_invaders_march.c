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
 */
#include "oled_canvas.h"

#define INV_W 8
#define INV_H 6
#define MARCH_MS 400u
#define DROP_MS 9000u
#define BOMB_TOP 46
#define BOMB_SPAN 44

static const uint8_t INVADER_A[6] = { 0x18, 0x3C, 0x7E, 0xDB, 0xFF, 0xA5 };
static const uint8_t INVADER_B[6] = { 0x24, 0x18, 0x3C, 0x5A, 0xFF, 0x81 };
static const uint8_t STARS[6][2] = { { 6, 4 }, { 19, 9 }, { 33, 3 }, { 47, 8 }, { 57, 5 }, { 26, 12 } };

/* Ping-pong 0..span, one step per `period` ms. */
static int tri(uint32_t t, uint32_t period, int span) {
    uint32_t phase = (t / period) % (uint32_t)(span * 2);
    if (phase > (uint32_t)span) phase = (uint32_t)span * 2u - phase;
    return (int)phase;
}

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
        if (((t / 300u + (uint32_t)i * 5u) & 3u) == 0u) {
            int x = STARS[i][0];
            int y = STARS[i][1];
            kso_px(c, x, y, true);
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
        } else {
            kso_px(c, STARS[i][0], STARS[i][1], true);
        }
    }
}

static void draw_floor(kso_canvas_t *c, uint32_t t) {
    int phase = (int)((t / 220u) & 3u);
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
    int off = tri(t, MARCH_MS, 6) - 6;                       /* -6 .. +6 px */
    int drop = (int)((t / DROP_MS) & 3u) * 3;                 /* formation sinks a rank */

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
        int by = BOMB_TOP + (int)((t / (11u + (uint32_t)i * 5u) + (uint32_t)i * 23u) % (uint32_t)BOMB_SPAN);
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

    int ship = 32 + kso_sin32(t / 520u) * 10 / 127;           /* the gun sways */
    int by = 108 - (int)((t / 9u) % 92u);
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
