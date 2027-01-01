// Animation: balanced
/*
 * PoC 972 — "Beacon Beam"
 * Left: a block pyramid fires a shimmering vertical beam into a starry sky
 * with orbiting light motes; each keypress cycles the effect icon (SPD/JMP/STR).
 * Right: top-down beam cross-section of nested rings with a rotating sweep
 * line plus the active effect readout, layer marquee and WPM counter.
 *
 * Motion: the beam width morphs with ease-in-out over 300 ms when a keypress
 * cycles the effect, the effect glyph pops up with ease-out-back, and rising
 * motes ease out (fast launch off the pyramid, gentle hang near the sky)
 * instead of a linear rise. Sweep rotation, orbit and twinkle stay linear /
 * ambient on purpose (restraint: one hero per frame). The starfield twinkle
 * is a Bayer-dithered density fade (kmo_dither_px) rather than a binary
 * blink, so stars soften in and out instead of popping.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define BC_APEX_Y 95

/* Original 7x7 effect glyphs, one byte per row, MSB = leftmost. */
static const uint8_t BC_GLYPH_SPD[7] = {0x30, 0x60, 0xF0, 0x30, 0x60, 0xC0, 0x00};
static const uint8_t BC_GLYPH_JMP[7] = {0x10, 0x38, 0xFE, 0x10, 0x10, 0x10, 0x00};
static const uint8_t BC_GLYPH_STR[7] = {0x10, 0x38, 0x7C, 0xFE, 0x7C, 0x38, 0x10};
static const uint8_t *const BC_GLYPH[3] = {BC_GLYPH_SPD, BC_GLYPH_JMP, BC_GLYPH_STR};
static const char *const BC_FX_NAME[3] = {"SPD", "JMP", "STR"};

static uint32_t bc_hash(uint32_t i) {
    return (i * 2654435761u + 31u) >> 24;
}

static void bc_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void bc_stars(kso_canvas_t *c, uint32_t now) {
    for (uint32_t i = 0; i < 22u; i++) {
        uint32_t h = bc_hash(i);
        int x = (int)(h & 63u);
        int y = (int)((h >> 6) % 88u);
        /* Bayer-dithered twinkle: per-star density ramp 16->0->16 (100 ms
           steps) instead of a hard on/off blink. */
        uint32_t tw = (now / 100u + (h >> 12) + i * 3u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
    }
}

/* Stacked block pyramid: 7-5-3-1 blocks of 7x7 with 1 px gaps. */
static void bc_pyramid(kso_canvas_t *c) {
    static const uint8_t counts[4] = {7, 5, 3, 1};
    for (int lvl = 0; lvl < 4; lvl++) {
        int n = counts[lvl];
        int y = 120 - lvl * 8;
        int x0 = 32 - n * 4;
        for (int i = 0; i < n; i++) {
            int bx = x0 + i * 8;
            kso_rect(c, bx, y, 7, 7, true);
            kso_px(c, bx + 2, y + 2, true);
            kso_px(c, bx + 4, y + 4, true);
            kso_px(c, bx + 2, y + 4, false);
        }
    }
    kso_hline(c, 0, 127, 64, true);
}

/* Beam width per effect; JMP pulses. */
static int bc_beam_w(unsigned fx, uint32_t now) {
    int w = 3;
    if (fx == 2u) w = 5;                                        /* STR: wide */
    if (fx == 1u) w = 3 + (kso_sin32(now / 240u) + 127) / 127; /* JMP: pulse */
    return w;
}

/* 0..2 px pop offset for the effect glyph in the 300 ms after a keypress. */
static int bc_glyph_pop(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (total == 0u || since >= 300u) return 0;
    return (1000 - kmo_ease_out_back(since, 300u)) * 2 / 1000;
}

/* Beam edges shimmer; effect picks width/mote speed. Motes orbit and rise. */
static void bc_beam(kso_canvas_t *c, const kso_state_t *s, unsigned fx) {
    int w = bc_beam_w(fx, s->now_ms);
    /* Ease the width morph over 300 ms whenever a keypress cycles the effect. */
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (total > 0u && since < 300u) {
        int wp = bc_beam_w((total - 1u) % 3u, s->now_ms);
        w = wp + (w - wp) * kmo_ease_in_out(since, 300u) / 1000;
    }
    for (int y = 0; y <= BC_APEX_Y; y++) {
        bool dash = ((unsigned)y + s->now_ms / 90u) % 4u != 0u;
        if (fx == 0u || dash) {                                 /* SPD: solid */
            kso_px(c, 32 - w, y, true);
            kso_px(c, 32 + w, y, true);
        }
        if (((unsigned)y * 7u + s->now_ms / 70u) % 11u == 0u) kso_px(c, 32 - w + 2, y, true);
        if (((unsigned)y * 5u + s->now_ms / 70u + 3u) % 13u == 0u) kso_px(c, 32 + w - 2, y, true);
    }
    unsigned step = (fx == 0u) ? 40u : 90u;                      /* SPD: fast motes */
    uint32_t rise_ms = (uint32_t)(BC_APEX_Y + 1) * step * 2u;   /* full rise cycle */
    for (int i = 0; i < 6; i++) {
        uint32_t ang = s->now_ms / step + (uint32_t)i * 11u;
        int r = 1 + (i & 1) * (w - 2 > 0 ? w - 2 : 1);
        int x = 32 + kso_sin32(ang) * r / 127;
        /* Ease-out rise: motes launch fast and hang near the sky before recycling. */
        uint32_t age = (s->now_ms + (uint32_t)i * 53u * step * 2u) % rise_ms;
        int y = BC_APEX_Y - kmo_ease_out_long(age, rise_ms) * (BC_APEX_Y + 1) / 1000;
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
        kso_px(c, x, y + 1, true);
    }
}

static void bc_fx_panel(kso_canvas_t *c, const kso_state_t *s, unsigned fx) {
    int pop = bc_glyph_pop(s);
    kso_fill_rect(c, 44, 0, 20, 20, false);
    kso_rect(c, 44, 0, 20, 20, true);
    kso_blit_mask(c, 47, 2 + pop, 7, 7, BC_GLYPH[fx], true);
    kso_draw_text_centered(c, 54, 11, BC_FX_NAME[fx], true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    unsigned fx = (s->left_presses + s->right_presses) % 3u;
    bc_stars(c, s->now_ms);
    bc_beam(c, s, fx);
    bc_pyramid(c);
    bc_fx_panel(c, s, fx);
}

/* Top-down view: nested square rings, rotating sweep, orbiting motes. */
static void bc_cross_section(kso_canvas_t *c, const kso_state_t *s, unsigned fx) {
    int cx = 32, cy = 46;
    kso_rect(c, cx - 22, cy - 22, 45, 45, true);
    kso_rect(c, cx - 15, cy - 15, 31, 31, true);
    kso_rect(c, cx - 8, cy - 8, 17, 17, true);
    uint32_t ang = s->now_ms / 110u;
    int ex = cx + kso_sin32(ang) * 21 / 127;
    int ey = cy + kso_sin32(ang + 8u) * 21 / 127;
    kso_line(c, cx, cy, ex, ey, true);
    kso_fill_circle(c, cx, cy, 2, true);
    unsigned step = (fx == 0u) ? 60u : 130u;
    for (int i = 0; i < 5; i++) {
        uint32_t a = s->now_ms / step + (uint32_t)i * 13u;
        int r = 8 + (int)(i % 3) * 7;
        int x = cx + kso_sin32(a) * r / 127;
        int y = cy + kso_sin32(a + 8u) * r / 127;
        kso_px(c, x, y, true);
    }
    kso_draw_text_centered(c, 32, 74, "BEAM", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    unsigned fx = (s->left_presses + s->right_presses) % 3u;
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    bc_cross_section(c, s, fx);

    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);

    kso_fill_rect(c, 0, 96, 64, 32, false);
    kso_hline(c, 0, 96, 64, true);
    kso_blit_mask(c, 4, 103 + bc_glyph_pop(s), 7, 7, BC_GLYPH[fx], true);
    kso_draw_text(c, 14, 104, BC_FX_NAME[fx], true);
    kso_draw_text(c, 34, 104, "FX", true);
    kso_draw_text(c, 2, 115, "WPM", true);
    bc_draw_u32(c, 26, 115, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
