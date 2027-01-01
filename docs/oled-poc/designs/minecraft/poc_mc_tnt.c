// Animation: always
/*
 * PoC 949 — "TNT Fuse Chain"
 * Left: two TNT blocks on a ground line with a fuse spark that burns down
 * and blinks faster near the end, then a full white flash frame, an expanding
 * blast ring, rubble and rising smoke while the second TNT lights off the
 * first and pops in turn.
 * Right: blast overlay rings plus a FUSE countdown bar that drains to zero,
 * flips to a blinking full bar and a big BOOM readout.
 *
 * Motion: 200 ms rattle anticipation before each blast, ease-in fuse sparks
 * and countdown drain, ease-out blast rings whose secondary ring lags 100 ms
 * (follow-through); smoke/twinkle periods quantized to 100 ms frames.
 * The fuse sparks pulse, the white flash frame and the full-bar blink fade,
 * and the ember twinkles shimmer through the 4x4 Bayer matrix
 * (kmo_dither_px / kmo_fade_*_level) instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define TN_CYCLE 6000u
#define TN_FUSE_END 3600u
#define TN_FLASH_END 3900u
#define TN_B2_LIGHT 4300u
#define TN_B2_FLASH 4800u
#define TN_B2_FLASH_END 5000u

static uint32_t tn_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Block body: filled slab with a cleared band carrying the label. */
static void tn_block(kso_canvas_t *c, int x, int y, int w, int h, bool gone) {
    if (gone) {
        for (uint32_t i = 0; i < 8u; i++) {
            uint32_t hsh = tn_hash(i * 5u + (uint32_t)(x + y));
            kso_px(c, x + 1 + (int)(hsh % (uint32_t)(w - 2)),
                     y + h - 1 - (int)((hsh >> 8) % 4u), true);
        }
        return;
    }
    kso_fill_rect(c, x, y, w, h, true);
    kso_fill_rect(c, x + 1, y + h / 2 - 5, w - 2, 10, false);
    kso_draw_text_centered(c, x + w / 2, y + h / 2 - 4, "TNT", false);
}

/* Plus spark; pulse period shrinks once t passes fast_after. The spark
 * pulses through the Bayer matrix (density triangle) instead of a hard
 * on/off blink. */
static void tn_spark(kso_canvas_t *c, int x, int y, uint32_t t, uint32_t fast_after) {
    uint32_t per = t > fast_after ? 100u : 200u;
    uint32_t ph = (t % (per * 2u)) * 16u / per; /* 0..31 over two periods */
    int lvl = ph < 16u ? (int)ph : 32 - (int)ph; /* 0..16..0 triangle */
    kmo_dither_px(c, x, y, lvl);
    kmo_dither_px(c, x + 1, y, lvl);
    kmo_dither_px(c, x - 1, y, lvl);
    kmo_dither_px(c, x, y + 1, lvl);
    kmo_dither_px(c, x, y - 1, lvl);
}

static void tn_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % TN_CYCLE;

    if (t >= TN_FUSE_END && t < TN_FLASH_END) {
        /* white flash frame: Bayer-dithered fill fading out over the 300 ms
           instead of a hard full-white cut */
        int lvl = kmo_fade_out_level(t - TN_FUSE_END, TN_FLASH_END - TN_FUSE_END);
        for (int y = 0; y < (int)KSO_HEIGHT; y++) {
            for (int x = 0; x < (int)KSO_WIDTH; x++) {
                kmo_dither_px(c, x, y, lvl);
            }
        }
        return;
    }

    /* ground */
    kso_hline(c, 0, 104, 64, true);
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = tn_hash(i * 3u + 7u);
        kso_px(c, (int)(h % 64u), 106 + (int)((h >> 8) % 20u), true);
    }

    /* anticipation: each block rattles for 200 ms before it blows */
    int sha = 0;
    int shb = 0;
    if (t >= TN_FUSE_END - 200u && t < TN_FUSE_END) sha = ((t / 100u) % 2u == 0u) ? -1 : 1;
    if (t >= TN_B2_FLASH - 200u && t < TN_B2_FLASH) shb = ((t / 100u) % 2u == 0u) ? -1 : 1;

    bool a_gone = t >= TN_FLASH_END;
    bool b_gone = t >= TN_B2_FLASH_END;
    tn_block(c, 4 + sha, 76, 20, 28, a_gone);
    tn_block(c, 40 + shb, 76, 20, 28, b_gone);

    /* fuse of block A with traveling spark; the spark accelerates (ease-in)
       as the fuse burns toward the blast */
    if (!a_gone) {
        kso_vline(c, 14 + sha, 60, 17, true);
        uint32_t f = t < TN_FUSE_END ? t : TN_FUSE_END;
        int sy = 76 - kmo_ease_in_long(f, TN_FUSE_END) * 16 / 1000;
        tn_spark(c, 14 + sha, sy, t, 3000u);
        /* smoke wisps above the spark */
        for (uint32_t i = 0; i < 4u; i++) {
            int wy = sy - 2 - (int)((s->now_ms / 200u + i * 5u) % 10u);
            int wx = 14 + sha + kso_sin32(s->now_ms / 200u + i * 8u) * 3 / 127;
            kso_px(c, wx, wy, true);
        }
    }

    /* chained fuse on block B once the first blast has gone off; the spark
       rushes down its 500 ms fuse and reaches the end exactly at the pop */
    if (t >= TN_B2_LIGHT && !b_gone) {
        kso_vline(c, 50 + shb, 60, 17, true);
        uint32_t bt = t - TN_B2_LIGHT;
        int sy = 76 - kmo_ease_in(bt, TN_B2_FLASH - TN_B2_LIGHT) * 16 / 1000;
        tn_spark(c, 50 + shb, sy, t, 0u); /* always fast blink */
    }

    /* blast ring from block A plus rising smoke; the ring expands fast and
       settles (ease-out), smoke keeps rising after (follow-through) */
    if (t >= TN_FLASH_END) {
        uint32_t bt = t - TN_FLASH_END; /* 0..2100 */
        int r = kmo_ease_out_long(bt, 2100u) * 42 / 1000; /* 0..42 */
        if (bt < 300u) kso_fill_circle(c, 14, 72, 9, true);
        if (r > 1) {
            kso_fill_circle(c, 14, 72, r, true);
            kso_fill_circle(c, 14, 72, r - 2, false);
        }
        for (uint32_t i = 0; i < 9u; i++) {
            uint32_t h = tn_hash(i * 11u + 3u);
            int x = 14 + (int)(h % 17u) - 8 + kso_sin32(s->now_ms / 300u + i * 5u) * 2 / 127;
            uint32_t tick = bt / 100u;
            uint32_t spd = 1u + (h % 2u); /* 1-2 px per 100 ms frame */
            int y = 104 - (int)((tick * spd + (h % 50u)) % 60u);
            kso_px(c, x, y, true);
            kso_px(c, x + 1, y, true);
        }
    }

    /* second flash: block B pops in turn; ring snaps out with ease-out */
    if (t >= TN_B2_FLASH && t < TN_B2_FLASH_END) {
        kso_fill_rect(c, 40, 76, 20, 28, true);
        int r2 = kmo_ease_out(t - TN_B2_FLASH, 200u) * 5 / 1000;
        if (r2 > 1) {
            kso_fill_circle(c, 50, 72, r2, true);
            kso_fill_circle(c, 50, 72, r2 - 2, false);
        }
    }

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "TNT FUSE BLAST TNT FUSE BLAST TNT FUSE BLAST TNT FUSE", s->now_ms, true);
}

/* 5x7 glyph drawn scale-times bigger. */
static void tn_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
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

static void tn_big_u32(kso_canvas_t *c, int cx, int y, uint32_t v, int scale) {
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
        tn_big_char(c, x, y, tmp[k], scale, true);
        x += 6 * scale;
    }
}

static void tn_big_text(kso_canvas_t *c, int cx, int y, const char *text, int scale) {
    int w = kso_text_width(text) * scale;
    int x = cx - w / 2;
    for (; *text; text++, x += 6 * scale) tn_big_char(c, x, y, *text, scale, true);
}

static void tn_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % TN_CYCLE;

    kso_draw_text_centered(c, 32, 2, "FUSE", true);
    kso_hline(c, 0, 10, 64, true);

    /* countdown bar: drains slow then plunges (ease-in) like the spark */
    kso_rect(c, 4, 14, 56, 9, true);
    if (t < TN_FUSE_END) {
        int p = kmo_ease_in_long(t, TN_FUSE_END);
        kso_fill_rect(c, 5, 15, 54 - p * 54 / 1000, 7, true);
    } else {
        /* full bar pulses through the Bayer matrix (800 ms cycle) instead
           of a hard on/off blink */
        uint32_t bt = t % 800u;
        int lvl = bt < 400u ? kmo_fade_in_level(bt, 400u)
                            : kmo_fade_out_level(bt - 400u, 400u);
        for (int yy = 15; yy < 22; yy++) {
            for (int xx = 5; xx < 59; xx++) {
                kmo_dither_px(c, xx, yy, lvl);
            }
        }
    }

    if (t < TN_FUSE_END) {
        tn_big_u32(c, 32, 30, (TN_FUSE_END - t) / 100u, 2);
        kso_draw_text_centered(c, 32, 48, "LEFT", true);
    } else {
        tn_big_text(c, 32, 30, "BOOM", 2);
    }

    /* blast overlay rings, radial ticks and smoke; primary ring eases out,
       secondary ring lags 100 ms (follow-through) */
    if (t >= TN_FLASH_END) {
        uint32_t bt = t - TN_FLASH_END;
        int r1 = kmo_ease_out_long(bt, 2100u) * 35 / 1000;
        uint32_t bt2 = bt > 100u ? bt - 100u : 0u;
        int r2 = 3 + kmo_ease_out_long(bt2, 2000u) * 19 / 1000;
        if (r1 > 1) {
            kso_fill_circle(c, 32, 84, r1, true);
            kso_fill_circle(c, 32, 84, r1 - 2, false);
        }
        if (r2 > 1 && r2 < 40) {
            kso_fill_circle(c, 32, 84, r2, true);
            kso_fill_circle(c, 32, 84, r2 - 1, false);
        }
        for (uint32_t i = 0; i < 8u; i++) {
            uint32_t ph = i * 4u + s->now_ms / 500u;
            int x = 32 + kso_sin32(ph) * r1 / 127;
            int y = 84 + kso_sin32(ph + 8u) * r1 / 127;
            kso_px(c, x, y, true);
        }
        for (uint32_t i = 0; i < 6u; i++) {
            uint32_t h = tn_hash(i * 13u + 9u);
            int x = 32 + (int)(h % 25u) - 12;
            uint32_t tick = bt / 100u;
            uint32_t spd = 1u + (h % 2u);
            int y = 100 - (int)((tick * spd + (h % 30u)) % 40u);
            kso_px(c, x, y, true);
        }
    } else {
        /* ember twinkles keep the half moving while the fuse burns;
           they shimmer by Bayer density (was a hard on/off blink) */
        for (uint32_t i = 0; i < 10u; i++) {
            uint32_t h = tn_hash(i * 7u + 21u);
            int x = 4 + (int)(h % 56u);
            int y = 30 + (int)((h >> 8) % 70u);
            uint32_t tw = (s->now_ms / 100u + h) % 32u;
            int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
            kmo_dither_px(c, x, y, lvl);
            kmo_dither_px(c, x + 1, y, lvl);
            kmo_dither_px(c, x, y + 1, lvl);
        }
    }

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "GUNPOWDER CHAIN REACTION GUNPOWDER CHAIN REACTION GUN", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) tn_render_left(c, s);
    else tn_render_right(c, s);
}
