// Animation: always
/*
 * PoC 968 — "Splash Screen"
 *
 * Left: a big 2x blocky MINE/CRAFT logo over dotted blocky terrain, twinkling
 * stars, a hashed splash line wobbling beside the logo (sin32) and a blinking
 * PRESS KEY prompt.
 * Right: a rotating item showcase (dashed spin ring, cycling original item
 * masks with a flip wobble) above drifting clouds and a scrolling
 * '100% original!' marquee.
 *
 * Motion notes: each item swap gets a 100 ms anticipation dip, then an
 * ease-out-back pop-in, while the name label follows one frame later
 * (stagger) on an ease-out slide. Ambient layers (clouds, spin ring,
 * marquee) keep their constant drift so the eye has static anchors.
 * The starfield twinkles, the PRESS KEY prompt breathes and the slot pips
 * crossfade through the 4x4 Bayer matrix (kmo_dither_px / kmo_fade_*_level)
 * instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define MS_ITEM_COUNT 5u
#define MS_SPLASH_COUNT 8u

static uint32_t ms_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Original 16x16 blocky item masks, row-major MSB-first (2 bytes per row). */
static const uint8_t MS_ITEM_SWORD[32] = {
    0x00, 0x00, 0x03, 0x00, 0x03, 0x00, 0x03, 0x00,
    0x03, 0x00, 0x03, 0x00, 0x03, 0x00, 0x03, 0x00,
    0x03, 0x00, 0x03, 0x00, 0x3F, 0xF0, 0x03, 0x00,
    0x03, 0xC0
};
static const uint8_t MS_ITEM_PICKAXE[32] = {
    0x00, 0x00, 0x7C, 0x3E, 0xFE, 0x7F, 0x3F, 0xFE,
    0x0F, 0xF8, 0x03, 0x80, 0x03, 0x80, 0x03, 0x80,
    0x03, 0x80, 0x03, 0x80, 0x03, 0x80, 0x03, 0x80,
    0x03, 0x80, 0x03, 0x80, 0x03, 0x80, 0x00, 0x00
};
static const uint8_t MS_ITEM_APPLE[32] = {
    0x01, 0x80, 0x03, 0xC0, 0x0F, 0xF0, 0x1F, 0xF8,
    0x3F, 0xFC, 0x3F, 0xFC, 0x3F, 0xFC, 0x3F, 0xFC,
    0x3F, 0xFC, 0x1F, 0xF8, 0x1F, 0xF8, 0x0F, 0xF0,
    0x07, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
static const uint8_t MS_ITEM_DIAMOND[32] = {
    0x00, 0x00, 0x07, 0xE0, 0x0F, 0xF0, 0x1C, 0x38,
    0x3F, 0xFC, 0x3F, 0xFC, 0x1F, 0xF8, 0x0F, 0xF0,
    0x07, 0xE0, 0x03, 0xC0, 0x01, 0x80, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};
static const uint8_t MS_ITEM_BOW[32] = {
    0x00, 0x00, 0xC0, 0x06, 0x60, 0x0C, 0x60, 0x0C,
    0x30, 0x18, 0x30, 0x18, 0x18, 0x30, 0x1C, 0x60,
    0x1C, 0x60, 0x18, 0x30, 0x30, 0x18, 0x30, 0x18,
    0x60, 0x0C, 0x60, 0x0C, 0xC0, 0x06, 0x00, 0x00
};
static const uint8_t *const MS_ITEM_TBL[MS_ITEM_COUNT] = {
    MS_ITEM_SWORD, MS_ITEM_PICKAXE, MS_ITEM_APPLE, MS_ITEM_DIAMOND, MS_ITEM_BOW
};
static const char *const MS_ITEM_NAMES[MS_ITEM_COUNT] = {
    "SWORD", "PICKAXE", "APPLE", "DIAMOND", "BOW"
};
static const char *const MS_SPLASH[MS_SPLASH_COUNT] = {
    "WOBBLE!", "BLOCKY!", "SPLASH!", "100% FUN!",
    "RETRO!", "ORIGINAL!", "POC 968!", "WOOHOO!"
};

/* 5x7 font glyph drawn as scale x scale blocks. */
static void ms_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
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

static int ms_big_width(const char *t, int scale) {
    size_t n = strlen(t);
    return n == 0 ? 0 : (int)(n * 6u * (size_t)scale - (size_t)scale);
}

static void ms_big_text_centered(kso_canvas_t *c, int cx, int y, const char *t, int scale, bool on) {
    int x = cx - ms_big_width(t, scale) / 2;
    for (; *t; t++, x += 6 * scale) ms_big_char(c, x, y, *t, scale, on);
}

/* 16x16 mask blit with optional horizontal flip for the spin wobble. */
static void ms_blit16(kso_canvas_t *c, int x, int y, const uint8_t *rows, bool flip) {
    for (int j = 0; j < 16; j++) {
        for (int i = 0; i < 16; i++) {
            int src = flip ? 15 - i : i;
            if (rows[j * 2 + (src >> 3)] & (uint8_t)(0x80u >> (src & 7u))) {
                kso_px(c, x + i, y + j, true);
            }
        }
    }
}

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void ms_dither_text_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) kmo_dither_px(c, x + col, y + row, level);
            }
        }
    }
}

static void ms_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* twinkling stars behind everything, Bayer-dithered density fades
       (was a random hard on/off blink) */
    for (uint32_t i = 0; i < 24u; i++) {
        int x = (int)(ms_hash(i * 2u) & 63u);
        int y = 2 + (int)(ms_hash(i * 2u + 1u) % 42u);
        uint32_t tw = (now / 100u + i * 7u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
    }

    /* big blocky logo */
    ms_big_text_centered(c, 32, 18, "MINE", 2, true);
    ms_big_text_centered(c, 32, 36, "CRAFT", 2, true);

    /* hashed splash line, wobbling on a sin32 */
    uint32_t si = ms_hash(s->left_presses + s->right_presses) % MS_SPLASH_COUNT;
    int wob = kso_sin32(now / 7u) * 3 / 127;
    kso_draw_text_centered(c, 32, 56 + wob, MS_SPLASH[si], true);

    /* blocky terrain: grass lip + dotted dirt */
    kso_hline(c, 0, 100, 64, true);
    for (int y = 101; y < 128; y++) {
        for (int x = 0; x < 64; x++) {
            if ((ms_hash((uint32_t)x * 131u + (uint32_t)y * 17u) & 7u) == 0u) {
                kso_px(c, x, y, true);
            }
        }
    }

    /* prompt panel; the PRESS KEY text breathes through the Bayer matrix
       (1000 ms cycle) instead of a hard on/off blink */
    kso_fill_rect(c, 4, 110, 56, 11, false);
    kso_rect(c, 4, 110, 56, 11, true);
    uint32_t bt = now % 1000u;
    int lvl = bt < 500u ? kmo_fade_in_level(bt, 500u)
                        : kmo_fade_out_level(bt - 500u, 500u);
    ms_dither_text_centered(c, 32, 112, "PRESS KEY", lvl);
}

static void ms_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int cx = 32;
    int cy = 58;

    /* drifting blocky clouds */
    for (uint32_t i = 0; i < 3u; i++) {
        int x = (int)((now / 60u + i * 47u) % 84u) - 10;
        int y = 6 + (int)(ms_hash(i * 5u) % 12u);
        kso_fill_rect(c, x, y, 14, 3, true);
        kso_fill_rect(c, x + 3, y - 2, 8, 2, true);
    }

    /* rotating dashed ring around the pedestal */
    for (uint32_t i = 0; i < 16u; i++) {
        if ((ms_hash(i) & 1u) != 0u) continue;
        uint32_t ph = (now / 90u + i * 2u) & 31u;
        int x = cx + kso_sin32(ph) * 27 / 127;
        int y = cy + kso_sin32(ph + 8u) * 27 / 127;
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
        kso_px(c, x, y + 1, true);
    }

    /* showcase item cycles with a flip wobble; each swap gets a 100 ms
     * anticipation dip, then an ease-out-back pop-in, while the name label
     * follows one frame later (stagger) on an ease-out slide */
    uint32_t slot = (now / 1600u) % MS_ITEM_COUNT;
    uint32_t slot_t = now % 1600u;
    bool flip = ((now / 400u) & 1u) == 0u;
    int oy = 0;
    if (slot_t >= 1500u) {
        oy = 2; /* anticipation dip before the swap */
    } else if (slot_t < 300u) {
        oy = (1000 - kmo_ease_out_back(slot_t, 300u)) * 10 / 1000;
    }
    ms_blit16(c, cx - 8, cy - 8 + oy, MS_ITEM_TBL[slot], flip);
    int ny = 96; /* staggered: label waits one frame, then slides up */
    if (slot_t >= 100u) {
        ny = 92 + (1000 - kmo_ease_out(slot_t - 100u, 300u)) * 4 / 1000;
    }
    kso_draw_text_centered(c, 32, ny, MS_ITEM_NAMES[slot], true);

    /* slot pips; the active pip crossfades through the Bayer matrix over
       the first 100 ms after a swap (was a binary on/off switch) */
    for (uint32_t i = 0; i < MS_ITEM_COUNT; i++) {
        int pip_lvl;
        if (slot_t < 100u) {
            uint32_t prev = (slot + MS_ITEM_COUNT - 1u) % MS_ITEM_COUNT;
            if (i == slot) pip_lvl = kmo_fade_in_level(slot_t, 100u);
            else if (i == prev) pip_lvl = kmo_fade_out_level(slot_t, 100u);
            else pip_lvl = 0;
        } else {
            pip_lvl = i == slot ? 16 : 0;
        }
        for (int yy = 104; yy < 108; yy++) {
            for (int xx = 8 + (int)i * 10; xx < 14 + (int)i * 10; xx++) {
                kmo_dither_px(c, xx, yy, pip_lvl);
            }
        }
    }

    kso_draw_marquee_centered(c, 0, 64, 118, "100% original!", now, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) ms_render_left(c, s);
    else ms_render_right(c, s);
}
