// Animation: balanced
/*
 * PoC 53 — "Spooky Night" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, easing down when idle. Every pixel is
 * derived from now_ms and the state snapshot, so identical inputs always
 * produce identical frames; the file keeps no persistent static state.
 * Typing energy (WPM plus a press within the last 1.6 s) gusts the candle
 * and makes the ghost gasp.
 *
 * Left:  wide jack-o'-lantern: fill_round_rect body, stem rect on top,
 *        cleared vertical ribs, dark carved face (triangle eyes, small
 *        triangle nose, zigzag grin). Rim pixels and grin corners toggle on
 *        a hash of now_ms/120 for candle flicker. SPOOKY wobbles per
 *        character; layer name rides on top, WPM sits at the bottom.
 * Right: crescent moon (filled circle minus an offset circle), three bats
 *        crossing the sky with a sine bob and a two-frame wing flap, a
 *        bobbing ghost with a wavy hem, and a tombstone carved with RIP and
 *        the total presses rendered as a year.
 */
#include "oled_canvas.h"

/* Pumpkin body geometry, shared by the carve and flicker passes. */
#define BODY_X 4
#define BODY_Y 44
#define BODY_W 56
#define BODY_H 52
#define GRIN_X0 16                    /* zigzag grin column span */
#define GRIN_X1 48

/* Cheap deterministic hash; the candle re-rolls it every 120 ms. */
static uint32_t flick_hash(uint32_t n) {
    n ^= n >> 16;
    n *= 0x9e3779b9u;
    n ^= n >> 13;
    n *= 0x85ebca6bu;
    n ^= n >> 16;
    return n;
}

/* Typing energy 0..7: gustier candle, gasping ghost. */
static int energy_of(const kso_state_t *s) {
    int e = (int)(s->wpm / 14u);
    if (s->now_ms - s->last_press_ms < 1600u) e += 3;
    if (e > 7) e = 7;
    return e;
}

/* Filled upward triangle: apex at (cx, y), half-width `half` at the base. */
static void tri_up(kso_canvas_t *c, int cx, int y, int h, int half, bool on) {
    if (h < 2) return;
    for (int row = 0; row < h; row++) {
        int hw = half * row / (h - 1);
        kso_hline(c, cx - hw, y + row, 2 * hw + 1, on);
    }
}

/* Sawtooth 0/3 with period 8; the bias offsets top and bottom teeth. */
static int grin_step(int x, int bias) {
    return (((x + bias) >> 2) & 1) * 3;
}

static int grin_top(int x) { return 79 + grin_step(x, 0); }
static int grin_bot(int x) { return 88 + grin_step(x, 4); }

/* Carve the zigzag grin: both edges saw between two rows, out of phase. */
static void carve_grin(kso_canvas_t *c) {
    for (int x = GRIN_X0; x <= GRIN_X1; x++) {
        kso_vline(c, x, grin_top(x), grin_bot(x) - grin_top(x) + 1, false);
    }
}

/* Candle flicker: body rim pixels drop out and grin corners glow through,
 * both re-hashed from now_ms/120; typing raises the dropout density. */
static void candle_flicker(kso_canvas_t *c, uint32_t now_ms, int energy) {
    uint32_t phase = now_ms / 120u;
    int thresh = 1 + energy / 2;               /* 1..4 rim pixels of 8 */
    for (int y = BODY_Y; y < BODY_Y + BODY_H; y++) {
        for (int x = BODY_X; x < BODY_X + BODY_W; x++) {
            int rim = x <= BODY_X + 1 || x >= BODY_X + BODY_W - 2 ||
                     y <= BODY_Y + 1 || y >= BODY_Y + BODY_H - 2;
            if (!rim || !kso_get_px(c, x, y)) continue;
            bool exposed = !kso_get_px(c, x - 1, y) || !kso_get_px(c, x + 1, y) ||
                           !kso_get_px(c, x, y - 1) || !kso_get_px(c, x, y + 1);
            if (!exposed) continue;
            uint32_t h = flick_hash((phase << 12) ^ ((uint32_t)x << 6) ^ (uint32_t)y);
            if ((int)(h & 7u) < thresh) kso_px(c, x, y, false);
        }
    }
    /* Grin corners toggle between carved dark and candlelit. */
    const int xs[2] = {GRIN_X0, GRIN_X1 - 1};
    for (int i = 0; i < 2; i++) {
        int gx = xs[i];
        if ((flick_hash(phase * 17u + (uint32_t)i) & 1u) != 0u) {
            kso_fill_rect(c, gx, grin_top(gx), 2, 2, true);
            kso_fill_rect(c, gx, grin_bot(gx) - 1, 2, 2, true);
        }
    }
}

/* SPOOKY with a per-character y wobble. */
static void spooky_text(kso_canvas_t *c, uint32_t now_ms) {
    const char *t = "SPOOKY";
    int x = 32 - (6 * 6 - 1) / 2;
    for (int i = 0; i < 6; i++) {
        int dy = (kso_sin32(now_ms / 170u + (uint32_t)i * 5u) * 2) / 127;
        kso_draw_char(c, x + i * 6, 104 + dy, t[i], true);
    }
}

/* Unsigned decimal, no padding. */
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = energy_of(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 2, lname, true);

    /* Lit body, cleared vertical ribs, carved dark face. */
    kso_fill_round_rect(c, BODY_X, BODY_Y, BODY_W, BODY_H, 14, true);
    kso_vline(c, 13, 48, 44, false);
    kso_vline(c, 32, 48, 44, false);
    kso_vline(c, 51, 48, 44, false);
    tri_up(c, 21, 55, 12, 6, false);
    tri_up(c, 43, 55, 12, 6, false);
    tri_up(c, 32, 69, 7, 3, false);
    carve_grin(c);

    candle_flicker(c, s->now_ms, energy);
    kso_fill_rect(c, 29, 34, 7, 11, true);      /* stem rect on the lid */

    spooky_text(c, s->now_ms);
    kso_draw_text(c, 2, 118, "WPM", true);
    draw_u32(c, 26, 118, s->wpm);
}

/* 9x6 1bpp bat frames, MSB-first rows:
 *   wings up     wings down
 *   #.......#    ...#.#...   ears
 *   .#.....#.    ...###...   head
 *   ..#####..    .#######.   wings spread
 *   ...###...    .#..#..#.
 *   ...###...    #...#...#   wing tips low
 *   ...#.#...    ...#.#...   feet
 */
static const uint8_t BAT_UP[12] = {
    0x80, 0x80, 0x41, 0x00, 0x3E, 0x00, 0x1C, 0x00, 0x1C, 0x00, 0x14, 0x00
};
static const uint8_t BAT_DN[12] = {
    0x14, 0x00, 0x1C, 0x00, 0x7F, 0x00, 0x49, 0x00, 0x88, 0x80, 0x14, 0x00
};

/* Bobbing ghost: round head, per-column wavy hem; gasps while typing. */
static void ghost(kso_canvas_t *c, const kso_state_t *s, int energy) {
    int cx = 32 + (kso_sin32(s->now_ms / 650u) * 13) / 127;
    int gy = 64 + (kso_sin32(s->now_ms / 400u + 11u) * 5) / 127;
    kso_fill_circle(c, cx, gy, 8, true);
    for (int dx = -7; dx <= 7; dx++) {
        uint32_t ph = s->now_ms / 230u + (uint32_t)(dx + 7) * 3u;
        int hem = gy + 15 + (kso_sin32(ph) * 3) / 127;
        kso_vline(c, cx + dx, gy + 4, hem - (gy + 4) + 1, true);
    }
    kso_fill_rect(c, cx - 4, gy - 3, 2, 2, false);   /* eyes */
    kso_fill_rect(c, cx + 2, gy - 3, 2, 2, false);
    int gasp = energy >= 4 ? 2 : 0;                  /* mouth drops */
    kso_fill_rect(c, cx - 1, gy + 2, 3, 2 + gasp, false);
}

/* Tombstone: rounded outline, RIP, total presses carved as a year. */
static void tombstone(kso_canvas_t *c, const kso_state_t *s) {
    kso_round_rect(c, 10, 92, 42, 34, 10, true);
    kso_draw_text_centered(c, 32, 99, "RIP", true);
    kso_hline(c, 26, 110, 12, true);
    uint32_t year = 1700u + (s->left_presses + s->right_presses) % 300u;
    char yb[5] = {
        (char)('0' + (year / 1000u) % 10u),
        (char)('0' + (year / 100u) % 10u),
        (char)('0' + (year / 10u) % 10u),
        (char)('0' + year % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 113, yb, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = energy_of(s);

    /* Crescent moon: filled circle minus an offset circle. */
    kso_fill_circle(c, 16, 20, 12, true);
    kso_fill_circle(c, 23, 15, 10, false);

    /* Three bats cross the sky, bobbing on a sine, flapping two frames. */
    for (int i = 0; i < 3; i++) {
        int x = (int)(((s->now_ms / 20u) + (uint32_t)i * 43u) % 88u) - 12;
        int y = 33 + i * 4 + (kso_sin32(s->now_ms / 280u + (uint32_t)i * 9u) * 4) / 127;
        const uint8_t *spr =
            (((s->now_ms / 150u) + (uint32_t)i) & 1u) ? BAT_DN : BAT_UP;
        kso_blit_mask(c, x, y, 9, 6, spr, true);
    }

    ghost(c, s, energy);
    tombstone(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
