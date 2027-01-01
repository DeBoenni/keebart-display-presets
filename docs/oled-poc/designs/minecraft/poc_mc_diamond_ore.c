// Animation: balanced
/*
 * PoC 948 — "Diamond Ore Twinkle"
 * Left: stone-block wall whose diamond-ore blocks hash-twinkle; the block
 * under the crosshair gains one crack stage per keypress and pops into a
 * bobbing diamond pickup at the final stage.
 * Right: diamond count equal to total presses as big digits with a +1 flash
 * on fresh keypresses, over a sparkle field.
 *
 * Motion: crosshair glides between blocks (ease-in-out) and its brackets
 * clench on each press (ease-out); the pickup pops up with overshoot
 * (ease-out-back) and bobs on a sine; the +1 flash rises as it fades; all
 * periods quantized to 100 ms frames. The ore sparkles, the sparkle field
 * and the +1 popup fade through the 4x4 Bayer matrix (kmo_dither_px /
 * kmo_fade_out_level) instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define DO_BS 16

static uint32_t do_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static bool do_is_ore(int bx, int by) {
    return (do_hash((uint32_t)(bx * 8u + (uint32_t)by + 3u)) % 5u) == 0u;
}

/* Filled diamond (rotated square) centered at cx,cy with half-width r. */
static void do_gem(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        int ad = dy < 0 ? -dy : dy;
        int w = r - ad;
        if (w < 0) w = 0;
        kso_hline(c, cx - w, cy + dy, 2 * w + 1, on);
    }
}

static void do_wall(kso_canvas_t *c) {
    for (int x = 0; x < 64; x += DO_BS) kso_vline(c, x, 0, 128, true);
    kso_vline(c, 63, 0, 128, true);
    for (int y = 0; y < 128; y += DO_BS) kso_hline(c, 0, y, 64, true);
    for (int by = 0; by < 8; by++) {
        for (int bx = 0; bx < 4; bx++) {
            uint32_t h = do_hash((uint32_t)(bx * 16 + by * 5 + 1));
            for (int k = 0; k < 3; k++) {
                int px = bx * DO_BS + 2 + (int)((h >> (k * 5)) % 12u);
                int py = by * DO_BS + 2 + (int)(do_hash(h + (uint32_t)k * 7u) % 12u);
                kso_px(c, px, py, true);
            }
        }
    }
}

static void do_ores(kso_canvas_t *c, const kso_state_t *s) {
    for (int by = 0; by < 8; by++) {
        for (int bx = 0; bx < 4; bx++) {
            if (!do_is_ore(bx, by)) continue;
            int cx = bx * DO_BS + 8;
            int cy = by * DO_BS + 8;
            uint32_t h = do_hash((uint32_t)(bx * 31 + by * 7 + 5));
            int core = 1 + (int)(s->wpm / 48u);
            do_gem(c, cx, cy, core + 2, true);
            do_gem(c, cx, cy, core, false);
            kso_px(c, cx, cy, true);
            /* hash sparkle: a plus whose density twinkles through the Bayer
               matrix on a per-block phase (was a hard on/off blink) */
            uint32_t tw = (s->now_ms / 100u + h) % 32u;
            int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
            int sx = bx * DO_BS + 2 + (int)(h % 11u);
            int sy = by * DO_BS + 2 + (int)((h >> 9) % 11u);
            kmo_dither_px(c, sx, sy, lvl);
            kmo_dither_px(c, sx + 1, sy, lvl);
            kmo_dither_px(c, sx - 1, sy, lvl);
            kmo_dither_px(c, sx, sy + 1, lvl);
            kmo_dither_px(c, sx, sy - 1, lvl);
        }
    }
}

static void do_target(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t delta = s->now_ms - s->last_press_ms;
    int stage = (int)(total % 5u);
    int t = (int)((total / 5u) % 32u);
    int x0 = (t % 4) * DO_BS;
    int y0 = (t / 4) * DO_BS;
    /* reposition: glide from the previous block on the press that moves the
       target (ease-in-out) instead of teleporting */
    if (total > 0u && total % 5u == 0u && delta < 200u) {
        int pt = (int)(((total / 5u) - 1u) % 32u);
        int px0 = (pt % 4) * DO_BS;
        int py0 = (pt / 4) * DO_BS;
        int p = kmo_ease_in_out(delta, 200u);
        x0 = px0 + (x0 - px0) * p / 1000;
        y0 = py0 + (y0 - py0) * p / 1000;
    }
    /* crosshair corner brackets; arms clench in with ease-out on each press */
    int arm = 2 + kmo_ease_out(delta, 200u) * 2 / 1000;
    kso_hline(c, x0 + 1, y0 + 1, arm, true);
    kso_vline(c, x0 + 1, y0 + 1, arm, true);
    kso_hline(c, x0 + 15 - arm, y0 + 1, arm, true);
    kso_vline(c, x0 + 14, y0 + 1, arm, true);
    kso_hline(c, x0 + 1, y0 + 14, arm, true);
    kso_vline(c, x0 + 1, y0 + 15 - arm, arm, true);
    kso_hline(c, x0 + 15 - arm, y0 + 14, arm, true);
    kso_vline(c, x0 + 14, y0 + 15 - arm, arm, true);

    if (stage >= 4) {
        /* popped: rubble inside, diamond pickup pops up with overshoot
           (ease-out-back) then bobs on a smooth sine */
        kso_fill_rect(c, x0 + 1, y0 + 1, 14, 14, false);
        for (uint32_t i = 0; i < 7u; i++) {
            uint32_t h = do_hash(i * 3u + (uint32_t)t);
            kso_px(c, x0 + 2 + (int)(h % 12u), y0 + 2 + (int)((h >> 6) % 12u), true);
        }
        int lift = kmo_ease_out_back(delta, 300u) * 6 / 1000;
        int bob = (kso_sin32(s->now_ms / 25u) + 127) / 128;
        int gy = y0 + 2 - lift - bob;
        do_gem(c, x0 + 8, gy, 3, true);
        do_gem(c, x0 + 8, gy, 1, false);
    } else {
        for (int i = 0; i <= stage; i++) {
            int j = (int)((s->now_ms / 100u + (uint32_t)i) % 2u);
            kso_line(c, x0 + 8, y0 + 8, x0 + 2 + i * 2 + j, y0 + 2, true);
            kso_line(c, x0 + 8, y0 + 8, x0 + 13, y0 + 3 + i * 2, true);
            kso_line(c, x0 + 8, y0 + 8, x0 + 3, y0 + 13 - j, true);
        }
    }
}

static void do_sparkles(kso_canvas_t *c, const kso_state_t *s, uint32_t seed, int count,
                        int y0, int y1) {
    for (int i = 0; i < count; i++) {
        uint32_t h = do_hash((uint32_t)i * 2u + seed);
        int x = 2 + (int)(h % 60u);
        int y = y0 + (int)((h >> 8) % (uint32_t)(y1 - y0));
        /* Bayer-dithered twinkle (was a hard on/off blink) */
        uint32_t tw = (s->now_ms / 100u + h) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
        kmo_dither_px(c, x + 1, y, lvl);
        kmo_dither_px(c, x, y + 1, lvl);
    }
}

/* 5x7 glyph drawn scale-times bigger. */
static void do_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void do_big_u32(kso_canvas_t *c, int cx, int y, uint32_t v, int scale) {
    char tmp[10];
    int n = 0;
    if (v == 0u) tmp[n++] = '0';
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    int w = (n * 6 - 1) * scale;
    int x = cx - w / 2;
    for (int k = n - 1; k >= 0; k--) {
        do_big_char(c, x, y, tmp[k], scale, true);
        x += 6 * scale;
    }
}

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void do_dither_text(kso_canvas_t *c, int x, int y, const char *text, int level) {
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

static void do_render_left(kso_canvas_t *c, const kso_state_t *s) {
    do_wall(c);
    do_ores(c, s);
    do_target(c, s);
    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "STONE WALL ORE VEIN STONE WALL ORE VEIN STONE WALL ORE", s->now_ms, true);
}

static void do_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t delta = s->now_ms - s->last_press_ms;
    uint32_t shown = total > 99999u ? 99999u : total;

    kso_draw_text_centered(c, 32, 2, "DIAMONDS", true);
    kso_hline(c, 0, 10, 64, true);

    int bob = (kso_sin32(s->now_ms / 25u) + 127) / 85; /* smooth 0..2 sine bob */
    int gy = 26 + bob;
    do_gem(c, 32, gy, 6, true);
    do_gem(c, 32, gy, 3, false);
    kso_px(c, 32, gy, true);

    do_big_u32(c, 32, 46, shown, 2);

    if (delta < 500u) {
        /* +1 rises with ease-out while fading through the Bayer matrix
           (follow-through; was a hard on/off blink) */
        int rise = kmo_ease_out(delta, 500u) * 6 / 1000;
        int lvl = kmo_fade_out_level(delta, 500u);
        do_dither_text(c, 32 - kso_text_width("+1") / 2, 68 - rise, "+1", lvl);
    }

    do_sparkles(c, s, 11u, 14, 80, 108);

    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "DIAMOND ORE MINED DIAMOND ORE MINED DIAMOND ORE MINED", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) do_render_left(c, s);
    else do_render_right(c, s);
}
