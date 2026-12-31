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
 */
#include "oled_canvas.h"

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

/* 5x7 font drawn at 2x scale: 10x14 cell, 12 px pitch. */
static void draw_text2x(kso_canvas_t *c, int x, int y, const char *text) {
    for (const char *p = text; *p; p++, x += 12) {
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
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
    uint32_t idx = (s->now_ms / 3000u) % 3u;
    const char *r0 = FACES[tier][idx];
    const char *r1 = FACES[tier][(idx + 1u) % 3u];

    kso_draw_text_centered(c, 32, 2, MOODS[tier], true);
    kso_hline(c, 4, 12, 56, true);
    kso_rect(c, 2, 28, 60, 54, true);

    /* two big rows, bouncing out of phase */
    int b0 = (kso_sin32(s->now_ms / 140u) * 3) / 127;
    int b1 = (kso_sin32(s->now_ms / 140u + 16u) * 3) / 127;
    draw_text2x(c, 32 - text2x_width(r0) / 2, 34 + b0, r0);
    draw_text2x(c, 32 - text2x_width(r1) / 2, 62 + b1, r1);

    kso_hline(c, 4, 96, 56, true);
    kso_draw_text(c, 2, 102, "KEYS", true);
    draw_u32(c, 32, 102, s->left_presses + s->right_presses);
    for (int i = 0; i < 8; i++) {
        if (i < e) kso_fill_rect(c, 8 + i * 7, 116, 5, 5, true);
        else kso_rect(c, 8 + i * 7, 116, 5, 5, true);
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
    const char *face = surprised ? "O_O" : FACES[tier][(s->now_ms / 3000u) % 3u];

    int b = (kso_sin32(s->now_ms / 140u + 8u) * 3) / 127;
    kso_rect(c, 12, 4 + b, 40, 12, true);
    kso_draw_text_centered(c, 32, 6 + b, face, true);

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
