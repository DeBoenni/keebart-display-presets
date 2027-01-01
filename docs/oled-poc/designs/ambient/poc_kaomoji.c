// Animation: balanced
/*
 * PoC 211 — "Kaomoji Mood Board" (OLED 64x128, Sofle Choc Pro).
 *
 * A mood board of kaomoji drawn in the 5x7 font. Typing energy picks the
 * set; the board rotates every 3 s and its rows bounce out of phase.
 * A layer change forces a surprised face on the right half for 2 s.
 *
 * Left:  large two-row kaomoji board (5x7 font at 2x scale), tier chosen
 *        by typing energy, rotating every 3 s; key counter + energy pips.
 * Right: small kaomoji in a frame, mood label with blinking cursor, layer
 *        name; a layer change forces the surprised face (O_O) for 2 s.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms.
 *   HERO    — the face transitions: every 3000 ms rotation beat the rows
 *             crossfade through Bayer dither over 200 ms (ease-out), row 1
 *             staggered 100 ms after row 0 (follow-through), with a 100 ms
 *             eased anticipation crouch (rows dip 2 px) before the beat.
 *             On the right, a layer change crossfades the surprised face in
 *             over 200 ms and back out over the last 200 ms of its 2 s.
 *   SUPPORT — the rows bounce on a quantized 200 ms sine (naturally eased,
 *             never linear); the mood cursor blinks on a 200 ms beat.
 *   TEXTURE — the newest energy pip shimmers through Bayer dither on a
 *             200 ms sine instead of snapping on.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < (uint8_t)level;
}

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, bayer_on(x, y, level));
}

/* Crossfade level (0..16) for a 200 ms eased transition that started
 * `local` ms ago; 16 once the transition has completed. */
static int xfade_level(uint32_t local) {
    if (local >= 200u) return 16;
    return ease_out((int)(local * 256u / 200u)) * 16 / 256;
}

#define KM_ROT 3000u   /* board rotation beat */

static const char *MOODS[4] = { "CHILL", "HAPPY", "HYPE", "PANIC" };
static const char *FACES[4][3] = {
    { "-_-", "u_u", "~_~" },            /* 0 chill */
    { "^_^", "^-^", "(^o^)" },           /* 1 happy */
    { "^o^", "XD!", ">_<" },             /* 2 hype  */
    { "O_O", "@_@", "T_T" }              /* 3 panic */
};

/* Typing energy 0..8 from wpm + recency. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2500u) e += (int)((2500u - since) / 400u);
    }
    if (e > 8) e = 8;
    return e;
}

static int tier_of(int e) {
    if (e <= 1) return 0;
    if (e <= 4) return 1;
    if (e <= 6) return 2;
    return 3;
}

/* 2x text plotted through the Bayer matrix so faces can crossfade. */
static void draw_text2x_dither(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (const char *p = text; *p; p++, x += 12) {
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    for (int dy = 0; dy < 2; dy++) {
                        for (int dx = 0; dx < 2; dx++) {
                            if (bayer_on(x + col * 2 + dx, y + row * 2 + dy, level)) {
                                kso_px(c, x + col * 2 + dx, y + row * 2 + dy, true);
                            }
                        }
                    }
                }
            }
        }
    }
}

/* 1x text plotted through the Bayer matrix (right-half crossfades). */
static void draw_text_dither(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) && bayer_on(x + col, y + row, level)) {
                    kso_px(c, x + col, y + row, true);
                }
            }
        }
    }
}

static void draw_text_dither_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int w = kso_text_width(text);
    draw_text_dither(c, cx - w / 2, y, text, level);
}

static int text2x_width(const char *t) {
    int n = 0;
    while (t[n]) n++;
    return n == 0 ? 0 : n * 12 - 2;
}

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
    int e = energy_of(s);
    int tier = tier_of(e);
    uint32_t rot = s->now_ms % KM_ROT;
    uint32_t idx = (s->now_ms / KM_ROT) % 3u;

    kso_draw_text_centered(c, 32, 2, MOODS[tier], true);
    kso_hline(c, 4, 12, 56, true);
    kso_rect(c, 2, 28, 60, 54, true);

    /* bounce: quantized 200 ms sine (naturally eased), rows out of phase */
    int b0 = (kso_sin32(s->now_ms / 200u) * 3) / 127;
    int b1 = (kso_sin32(s->now_ms / 200u + 16u) * 3) / 127;
    /* anticipation: eased 2 px crouch during the 100 ms before the beat */
    if (rot >= KM_ROT - 100u) {
        int t = ease_in_out((int)((rot - (KM_ROT - 100u)) * 256u / 100u));
        b0 -= (2 * t) / 256;
        b1 -= (2 * t) / 256;
    }

    /* two big rows; each crossfades to the next face over 200 ms through
     * Bayer dither, row 1 staggered 100 ms after row 0 (follow-through) */
    for (int row = 0; row < 2; row++) {
        const char *cur = FACES[tier][(idx + (uint32_t)row) % 3u];
        const char *prev = FACES[tier][(idx + (uint32_t)row + 2u) % 3u];
        int y = (row == 0 ? 34 : 62) + (row == 0 ? b0 : b1);
        int lvl = 16;
        if (rot < 300u) {
            uint32_t start = (uint32_t)row * 100u;
            lvl = rot < start ? 0 : xfade_level(rot - start);
        }
        if (lvl < 16) {
            draw_text2x_dither(c, 32 - text2x_width(prev) / 2, y, prev, 16 - lvl);
        }
        if (lvl > 0) {
            draw_text2x_dither(c, 32 - text2x_width(cur) / 2, y, cur, lvl);
        }
    }

    kso_hline(c, 4, 96, 56, true);
    kso_draw_text(c, 2, 102, "KEYS", true);
    draw_u32(c, 32, 102, s->left_presses + s->right_presses);
    for (int i = 0; i < 8; i++) {
        if (i < e) {
            if (i == e - 1) {
                /* newest pip shimmers through Bayer dither (TEXTURE) */
                int level = 12 + kso_sin32(s->now_ms / 200u + (uint32_t)i * 3u) * 4 / 127;
                for (int yy = 0; yy < 5; yy++) {
                    for (int xx = 0; xx < 5; xx++) {
                        px_dither(c, 8 + i * 7 + xx, 116 + yy, level);
                    }
                }
            } else {
                kso_fill_rect(c, 8 + i * 7, 116, 5, 5, true);
            }
        } else {
            kso_rect(c, 8 + i * 7, 116, 5, 5, true);
        }
    }
}

/* Layer-change detector: advances only on a strictly newer timestamp. */
static uint32_t km_last_seen;
static uint8_t km_last_layer;
static uint32_t km_surprise_until;

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    if (s->now_ms > km_last_seen) {
        if (s->layer != km_last_layer) km_surprise_until = s->now_ms + 2000u;
        km_last_layer = s->layer;
        km_last_seen = s->now_ms;
    }
    bool surprised = ((uint32_t)(km_surprise_until - s->now_ms) <= 2000u);

    int e = energy_of(s);
    int tier = tier_of(e);
    const char *mood = MOODS[tier];
    uint32_t rot = s->now_ms % KM_ROT;
    uint32_t idx = (s->now_ms / KM_ROT) % 3u;
    const char *cur = FACES[tier][idx];
    const char *prev = FACES[tier][(idx + 2u) % 3u];

    int b = (kso_sin32(s->now_ms / 200u + 8u) * 3) / 127;
    kso_rect(c, 12, 4 + b, 40, 12, true);

    /* face: rotation crossfade (200 ms Bayer), overridden by the surprised
     * face which crossfades in over 200 ms and out over its last 200 ms */
    if (surprised) {
        uint32_t elapsed = 2000u - (uint32_t)(km_surprise_until - s->now_ms);
        int lvl = 16;
        if (elapsed < 200u) lvl = xfade_level(elapsed);
        else if (elapsed > 1800u) lvl = (int)((2000u - elapsed) * 16u / 200u);
        if (lvl < 16) draw_text_dither_centered(c, 32, 6 + b, cur, 16 - lvl);
        if (lvl > 0) draw_text_dither_centered(c, 32, 6 + b, "O_O", lvl);
    } else if (rot < 200u) {
        int lvl = xfade_level(rot);
        if (lvl < 16) draw_text_dither_centered(c, 32, 6 + b, prev, 16 - lvl);
        if (lvl > 0) draw_text_dither_centered(c, 32, 6 + b, cur, lvl);
    } else {
        kso_draw_text_centered(c, 32, 6 + b, cur, true);
    }

    kso_draw_text_centered(c, 32, 26, mood, true);
    if (((s->now_ms / 200u) & 1u) == 0u) {
        kso_draw_text(c, 32 + kso_text_width(mood) / 2 + 2, 26, "_", true);
    }

    char buf[11];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 10; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, 42, buf, true);

    kso_hline(c, 4, 56, 56, true);
    kso_draw_text(c, 2, 62, "WPM", true);
    draw_u32(c, 26, 62, s->wpm);

    int x = 2;
    if (s->locks & KSO_LOCK_CAPS) { kso_draw_text(c, x, 76, "CAPS", true); x += 26; }
    if (s->locks & KSO_LOCK_NUM) { kso_draw_text(c, x, 76, "NUM", true); x += 22; }
    if (s->locks & KSO_LOCK_SCROLL) { kso_draw_text(c, x, 76, "SCR", true); }
    if (!(s->locks & (KSO_LOCK_CAPS | KSO_LOCK_NUM | KSO_LOCK_SCROLL))) {
        kso_draw_text_centered(c, 32, 76, "NO LOCKS", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
