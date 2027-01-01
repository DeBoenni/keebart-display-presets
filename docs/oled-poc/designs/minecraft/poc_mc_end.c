// Animation: always
/*
 * PoC 958 — "The End"
 *
 * Always mode: 10 fps while awake. Stateless: the dragon's flight, the beam
 * sway and the starfield twinkle are all pure functions of now_ms.
 *
 * Left:  a floating end-stone island silhouette bobbing in the void with an
 *        end-rod light beam above it, while a blocky dragon silhouette flaps
 *        across the sky on a long 24 s cycle.
 * Right: the end gateway: a rounded gate frame over a twinkling starfield
 *        with a flickering THE END caption.
 *
 * Motion (kso_motion.h): the dragon crosses on an ease-in-out glide along a
 *        half-sine arc (rising to mid-sky at mid-crossing, settling at the
 *        far edge) instead of a linear sweep with an unrelated bob; the end
 *        rod and beam sway trail the island's bob by one frame
 *        (follow-through). Both starfields twinkle by Bayer-dithered density
 *        (kmo_dither_px) and the THE END caption breathes through the same
 *        matrix instead of random hard on/off flickers.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t ed_hash(uint32_t a) {
    return (a * 2654435761u + 97u) >> 24;
}

static uint32_t ed_hash2(uint32_t a, uint32_t b) {
    uint32_t h = (a * 2654435761u) ^ (b * 40503u) ^ 0x85ebca6bu;
    h ^= h >> 15;
    h *= 2246822519u;
    return h >> 24;
}

/* Original blocky dragon silhouettes, 16x8, row-major MSB-first. */
static const uint8_t ED_DRAGON_UP[16] = {
    0x01, 0x80, /* .......##....... */
    0x03, 0xC0, /* ......####...... */
    0x07, 0xE8, /* .....######..#.. */
    0xFC, 0xFF, /* ..############## */
    0xF8, 0xFD, /* ...###########.# */
    0x63, 0x80, /* .##..##..#...... */
    0xC0, 0x00, /* ##.............. */
    0x00, 0x00  /* ................ */
};
static const uint8_t ED_DRAGON_DN[16] = {
    0x00, 0x00, /* ................ */
    0x00, 0x08, /* ..............#. */
    0x00, 0x08, /* ..............#. */
    0xFC, 0xFF, /* ..############## */
    0xF8, 0xFD, /* ...###########.# */
    0x67, 0xE0, /* .##.#######..... */
    0x03, 0xC0, /* ......####...... */
    0x01, 0x80  /* .......##....... */
};

/* Floating island: filled wedge tapering to a point, speckled end stone. */
static void ed_island(kso_canvas_t *c, uint32_t now) {
    int top = 82 + kso_sin32(now / 700u) * 3 / 127;
    for (int y = top; y <= top + 30; y++) {
        int hw = (top + 30 - y) * 22 / 30;
        if (hw < 1) break;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, true);
        for (int x = 32 - hw; x <= 32 + hw; x += 2) {
            if (ed_hash2((uint32_t)x, (uint32_t)y) < 40u) kso_px(c, x, y, false);
        }
    }
    kso_hline(c, 32 - 22, top, 45, true); /* flat top edge */
}

/* End rod on the island top with a swaying dashed light beam. The sway
 * trails the island's bob by one frame (follow-through). */
static void ed_beam(kso_canvas_t *c, uint32_t now, int top) {
    uint32_t bt = now >= 100u ? now - 100u : 0u;
    int rx = 31 + kso_sin32(bt / 500u) * 2 / 127;
    kso_fill_rect(c, rx, top - 9, 3, 9, true);
    kso_px(c, rx, top - 10, true);
    kso_px(c, rx + 1, top - 11, true);
    kso_px(c, rx + 2, top - 10, true);
    for (int y = 14; y < top - 11; y++) {
        int w = 2 + (top - 11 - y) / 10;
        if (w > 6) w = 6;
        if ((y & 3) == 3) continue;
        int cx = rx + 1 + kso_sin32(bt / 500u + (uint32_t)y / 4u) * 2 / 127;
        kso_hline(c, cx - w / 2, y, w, true);
    }
}

/* Dragon crossing on a long cycle, wings alternating between two frames.
 * The glide is eased (ease-in-out over the 24 s cycle) and rides a
 * half-sine arc — rising to mid-sky at mid-crossing, settling at the far
 * edge — instead of a linear sweep with an unrelated vertical bob. */
static void ed_dragon(kso_canvas_t *c, uint32_t now) {
    uint32_t cycle = 24000u;
    int prog = kmo_ease_in_out_long(now % cycle, cycle);
    int x = -18 + prog * 104 / 1000;
    int y = 38 - kso_sin32((uint32_t)prog * 16u / 1000u) * 16 / 127;
    const uint8_t *mask = ((now / 200u) & 1u) != 0u ? ED_DRAGON_UP : ED_DRAGON_DN;
    kso_blit_mask(c, x, y, 16, 8, mask, true);
}

static void ed_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = ed_hash(i * 5u + 2u);
        int x = (int)(h % 64u);
        int y = 14 + (int)((h >> 8u) % 40u);
        /* Bayer-dithered twinkle (was a random hard on/off blink) */
        uint32_t tw = (now / 100u + i * 7u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
    }
    int top = 82 + kso_sin32(now / 700u) * 3 / 127;
    ed_island(c, now);
    ed_beam(c, now, top);
    ed_dragon(c, now);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "ENDER", true);
}

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void ed_dither_text_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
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

static void ed_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    kso_round_rect(c, 12, 34, 40, 56, 8, true);
    kso_round_rect(c, 15, 37, 34, 50, 6, true);
    for (uint32_t i = 0; i < 44u; i++) {
        uint32_t h = ed_hash(i * 3u + 1u);
        int x = (int)(h % 64u);
        int y = 14 + (int)((h >> 8u) % 100u);
        /* Bayer-dithered twinkle (was a random hard on/off blink) */
        uint32_t tw = (now / 100u + i * 3u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
    }
    /* THE END caption breathes via Bayer density (levels 8..16, 100 ms
     * steps) instead of a random hard on/off flicker. */
    uint32_t ct = (now / 100u) % 32u;
    int tri = ct < 16u ? (int)ct : 32 - (int)ct;
    ed_dither_text_centered(c, 32, 60, "THE END", 8 + tri / 2);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "GATEWAY", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) ed_render_left(c, s);
    else ed_render_right(c, s);
}
