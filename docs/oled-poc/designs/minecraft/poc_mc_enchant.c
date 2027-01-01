// Animation: balanced
/*
 * PoC 970 — "Enchanting Table"
 *
 * Left: a levitating open book on an enchanting table with eight hashed glyph
 * runes orbiting it; a keypress triggers a rune burst (particles fly outward,
 * flash ring) and one of three enchant lines scrolls in below.
 * Right: the cost readout — big 2x 'LVL 3', three bobbing lapis lazuli icons,
 * an XP bar filled by total presses and orbiting sparkles.
 *
 * Motion notes: a keypress first implodes the runes for one frame
 * (anticipation), then bursts them outward on an ease-out curve with an eased
 * flash ring; the enchant line popup is staggered one frame behind the burst
 * and slides up with ease-out; the XP bar eases to its new fill over 200 ms
 * after each press. The flash ring dissolves through the 4x4 Bayer matrix
 * (kmo_dither_px / kmo_fade_out_level) over its final 400 ms and the orbiting
 * sparkles twinkle by Bayer density instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define EN_BURST_MS 1400u
#define EN_LINE_MS 2000u
#define EN_LINE_COUNT 3u

static uint32_t en_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Original 8x8 lapis lazuli gem, row-major MSB-first. */
static const uint8_t EN_LAPIS[8] = {
    0x18, 0x3C, 0x66, 0xFF, 0x7E, 0x3C, 0x18, 0x00
};

static const char *const EN_LINES[EN_LINE_COUNT] = {
    "SHARP V", "EFF IV", "FORT III"
};

/* 5x7 font glyph drawn as scale x scale blocks. */
static void en_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static int en_big_width(const char *t, int scale) {
    size_t n = strlen(t);
    return n == 0 ? 0 : (int)(n * 6u * (size_t)scale - (size_t)scale);
}

static void en_big_text_centered(kso_canvas_t *c, int cx, int y, const char *t, int scale, bool on) {
    int x = cx - en_big_width(t, scale) / 2;
    for (; *t; t++, x += 6 * scale) en_big_char(c, x, y, *t, scale, on);
}

static void en_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t dt = now - s->last_press_ms;

    kso_draw_text_centered(c, 32, 4, "ENCHANT", true);

    /* table: top slab + two legs with a carved edge */
    kso_fill_rect(c, 10, 80, 44, 5, true);
    kso_fill_rect(c, 14, 85, 5, 22, true);
    kso_fill_rect(c, 45, 85, 5, 22, true);
    for (int x = 12; x < 54; x += 5) kso_px(c, x, 82, false);

    /* levitating open book: two pages, crease, page lines, cover rim */
    int by = 64 + kso_sin32(now / 18u) * 2 / 127;
    kso_fill_rect(c, 20, by, 11, 9, true);
    kso_fill_rect(c, 33, by, 11, 9, true);
    kso_vline(c, 31, by, 9, false);
    kso_vline(c, 32, by, 9, false);
    kso_hline(c, 22, by + 3, 7, false);
    kso_hline(c, 22, by + 6, 7, false);
    kso_hline(c, 35, by + 3, 7, false);
    kso_hline(c, 35, by + 6, 7, false);
    kso_rect(c, 19, by - 1, 26, 11, true);

    /* orbiting glyph runes; a keypress bursts them outward */
    int spread = 1;
    if (dt < 100u) {
        spread = 0; /* anticipation: one-frame implosion before the burst */
    } else if (dt < EN_BURST_MS) {
        spread = 1 + kmo_ease_out(dt, EN_BURST_MS) * 3 / 1000;
    }
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t ph = (now / 130u + i * 4u) & 31u;
        int x = 32 + kso_sin32(ph) * 26 * spread / 127;
        int y = by + 4 + kso_sin32(ph + 8u) * 9 * spread / 127;
        char g = (char)('A' + (int)(en_hash(i) % 26u));
        kso_draw_char(c, x - 2, y - 3, g, true);
    }

    /* burst flash ring around the book, expanding with ease-out; the ring
     * dissolves through the Bayer matrix over its final 400 ms */
    if (dt < EN_BURST_MS) {
        int r = 6 + kmo_ease_out(dt, EN_BURST_MS) * 26 / 1000;
        int lvl = dt > EN_BURST_MS - 400u
            ? kmo_fade_out_level(dt - (EN_BURST_MS - 400u), 400u)
            : 16;
        for (uint32_t k = 0; k < 16u; k++) {
            int x = 32 + kso_sin32(k * 2u) * r / 127;
            int y = by + 4 + kso_sin32(k * 2u + 8u) * r / 127;
            kmo_dither_px(c, x, y, lvl);
            kmo_dither_px(c, x + 1, y, lvl);
        }
    }

    /* enchant line popup picked from the press timestamp: staggered one
     * frame behind the burst, then slides up with ease-out */
    if (dt >= 100u && dt < EN_LINE_MS) {
        const char *line = EN_LINES[en_hash(s->last_press_ms) % EN_LINE_COUNT];
        int slide = (1000 - kmo_ease_out(dt - 100u, 300u)) * 14 / 1000;
        kso_fill_rect(c, 0, 110 + slide, 64, 12, false);
        kso_rect(c, 1, 111 + slide, 62, 10, true);
        kso_draw_marquee_centered(c, 2, 60, 113 + slide, line, dt - 100u, true);
    }
}

static void en_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t dt = now - s->last_press_ms;

    kso_draw_text_centered(c, 32, 6, "COST", true);
    en_big_text_centered(c, 32, 22, "LVL 3", 2, true);

    /* three lapis lazuli icons bobbing in a row */
    for (uint32_t i = 0; i < 3u; i++) {
        int x = 12 + (int)i * 20;
        int y = 52 + kso_sin32(now / 9u + i * 11u) * 2 / 127;
        kso_blit_mask(c, x, y, 8, 8, EN_LAPIS, true);
    }
    kso_draw_text_centered(c, 32, 66, "LAPIS", true);

    /* XP bar filled proportionally to total keypresses; each press eases
     * the fill to its new level over 200 ms */
    kso_draw_text(c, 8, 80, "XP", true);
    kso_rect(c, 8, 90, 48, 8, true);
    uint32_t total = s->left_presses + s->right_presses;
    int fill = (int)(46u * (total % 50u) / 50u);
    if (dt < 200u && total > 0u) {
        int prev = (int)(46u * ((total - 1u) % 50u) / 50u);
        if (fill >= prev) fill = prev + (fill - prev) * kmo_ease_out(dt, 200u) / 1000;
    }
    if (fill > 0) kso_fill_rect(c, 9, 91, fill, 6, true);

    /* orbiting sparkles, twinkling by Bayer density (was hard on/off) */
    for (uint32_t i = 0; i < 4u; i++) {
        uint32_t ph = (now / 160u + i * 8u) & 31u;
        int x = 32 + kso_sin32(ph) * 28 / 127;
        int y = 112 + kso_sin32(ph + 8u) * 10 / 127;
        uint32_t tw = (now / 100u + i * 5u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
        kmo_dither_px(c, x + 1, y, lvl);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) en_render_left(c, s);
    else en_render_right(c, s);
}
