// Animation: balanced
/*
 * PoC 50 — "News Ticker" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. The left half pins a fixed WPM band on top and scrolls two
 * status marquees whose text is formatted into one bounded stack buffer per
 * frame; the tape reels spin with now_ms. The right half stacks three
 * labelled bands (layer / key / locks); the live band cycles and a dashed rule
 * marches under each band. Everything is a pure function of now_ms + state
 * plus small change clocks for the crossfades.
 *
 * Left:  fixed WPM band, headline marquee (layer | key | locks), second
 *        marquee (mods | wpm | keys), spinning tape reels, ON AIR breathe.
 * Right: stacked LAYER / KEY / LOCKS bands with marching dash rules, breathing
 *        cursor on the key band, cycling live-band border, WPM + presses.
 *
 * Motion: linear phase is reserved for the continuous loops (marquees, reel
 *         spokes, marching dashes, live-band cycle) per spec; ease-out shapes
 *         every discrete beat.
 *         Hero:    the band values — on each change the new value Bayer-
 *                  crossfades in over 200 ms starting 100 ms after the change
 *                  (follow-through), while the previous value holds until then.
 *         Support: the ON AIR caption and the key-band cursor breathe through
 *                  Bayer ramps (200 ms ramps on a 1000 ms period) instead of
 *                  binary blinks.
 *         Texture: the marquees, reel spokes and marching dashes (loops).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define TK_FADE_MS   200u
#define TK_DELAY_MS  100u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

static void draw_text_fade_centered(kso_canvas_t *c, int cx, int y,
                                    const char *text, int level) {
    draw_text_fade(c, cx - kso_text_width(text) / 2, y, text, level);
}

/* Bounded append helpers: never write past cap-1, always terminate. */
static int put_ch(char *dst, int cap, int at, char ch) {
    if (at < cap - 1) dst[at++] = ch;
    dst[at] = '\0';
    return at;
}

static int put_str(char *dst, int cap, int at, const char *src) {
    while (*src != '\0') at = put_ch(dst, cap, at, *src++);
    return at;
}

static int put_u32(char *dst, int cap, int at, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) return put_ch(dst, cap, at, '0');
    while (v > 0u && n < 10) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    while (n > 0) at = put_ch(dst, cap, at, tmp[--n]);
    return at;
}

static int put_locks(char *dst, int cap, int at, uint8_t locks) {
    int first = 1;
    if (locks & KSO_LOCK_CAPS) { at = put_str(dst, cap, at, "CAPS"); first = 0; }
    if (locks & KSO_LOCK_NUM) {
        if (!first) at = put_ch(dst, cap, at, '+');
        at = put_str(dst, cap, at, "NUM"); first = 0;
    }
    if (locks & KSO_LOCK_SCROLL) {
        if (!first) at = put_ch(dst, cap, at, '+');
        at = put_str(dst, cap, at, "SCR"); first = 0;
    }
    if (first) at = put_str(dst, cap, at, "NONE");
    return at;
}

static int put_mods(char *dst, int cap, int at, uint8_t mods) {
    int first = 1;
    if (mods & KSO_MOD_CTRL) { at = put_str(dst, cap, at, "CTRL"); first = 0; }
    if (mods & KSO_MOD_SHIFT) {
        if (!first) at = put_ch(dst, cap, at, '+');
        at = put_str(dst, cap, at, "SHIFT"); first = 0;
    }
    if (mods & KSO_MOD_ALT) {
        if (!first) at = put_ch(dst, cap, at, '+');
        at = put_str(dst, cap, at, "ALT"); first = 0;
    }
    if (mods & KSO_MOD_GUI) {
        if (!first) at = put_ch(dst, cap, at, '+');
        at = put_str(dst, cap, at, "GUI"); first = 0;
    }
    if (first) at = put_str(dst, cap, at, "NONE");
    return at;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    put_u32(buf, 11, 0, v);
    kso_draw_text(c, x, y, buf, true);
}

/* Thin ring: r=1 is a plus shape, r>=2 an outline circle. */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Breathe level: 200 ms Bayer ramps on a 1000 ms period. */
static int breathe_level(uint32_t now_ms) {
    uint32_t ph = now_ms % 1000u;
    if (ph < 200u) return (int)(ph * 16u / 200u);
    if (ph < 500u) return 16;
    if (ph < 700u) return 16 - (int)((ph - 500u) * 16u / 200u);
    return 0;
}

/* Value-change clock for a band crossfade (follow-through fade-in). */
typedef struct {
    char cur[34];
    char prev[34];
    uint32_t ms;
    uint8_t primed;
} band_trk_t;

static band_trk_t lay_trk, key_trk, lock_trk;

static void copy_str(char *dst, const char *src, int cap) {
    int i = 0;
    while (i < cap - 1 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void band_update(band_trk_t *tr, const char *value, uint32_t now_ms) {
    if (tr->primed == 0u || strcmp(tr->cur, value) != 0) {
        copy_str(tr->prev, tr->primed ? tr->cur : value, 34);
        copy_str(tr->cur, value, 34);
        tr->ms = now_ms;
        tr->primed = 1u;
    }
}

/* Draw a band value with its follow-through crossfade: previous value until
 * 100 ms after the change, then the new value Bayer-fades in over 200 ms. */
static void band_draw(kso_canvas_t *c, band_trk_t *tr, int cx, int y,
                      const char *value, uint32_t now_ms) {
    band_update(tr, value, now_ms);
    uint32_t age = now_ms - tr->ms;
    if (age < TK_DELAY_MS && tr->prev[0] != '\0') {
        kso_draw_text_centered(c, cx, y, tr->prev, true);
    } else if (age < TK_DELAY_MS + TK_FADE_MS) {
        int p = ease_out((int)((age - TK_DELAY_MS) * 256u / TK_FADE_MS));
        draw_text_fade_centered(c, cx, y, value, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, cx, y, value, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* fixed WPM band on top (inverted) */
    kso_fill_rect(c, 0, 0, 64, 16, true);
    kso_draw_text(c, 3, 5, "WPM", false);
    char w[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 28, 5, w, false);

    /* headline marquee: layer | key | locks (continuous loop: linear) */
    char line[72];
    int at = 0;
    at = put_str(line, 72, at, "LYR ");
    at = put_str(line, 72, at, s->layer_name[0] ? s->layer_name : "BASE");
    at = put_str(line, 72, at, " | KEY ");
    at = put_str(line, 72, at, s->last_key[0] ? s->last_key : "-");
    at = put_str(line, 72, at, " | ");
    at = put_locks(line, 72, at, s->locks);
    kso_draw_marquee_centered(c, 0, 64, 24, line, s->now_ms, true);

    /* second marquee: mods | wpm | key count */
    at = 0;
    at = put_str(line, 72, at, "MODS ");
    at = put_mods(line, 72, at, s->mods);
    at = put_str(line, 72, at, " | WPM ");
    at = put_u32(line, 72, at, s->wpm);
    at = put_str(line, 72, at, " | ");
    at = put_u32(line, 72, at, (s->left_presses + s->right_presses) % 100000u);
    at = put_str(line, 72, at, " KEYS");
    kso_draw_marquee_centered(c, 0, 64, 40, line, s->now_ms, true);

    kso_hline(c, 0, 54, 64, true);

    /* tape reels with spinning spokes (continuous loop: linear, quantized
     * to 100 ms per the motion spec) */
    for (int i = 0; i < 2; i++) {
        int cx = i == 0 ? 16 : 48;
        ring(c, cx, 78, 8);
        uint32_t a = s->now_ms / 100u + (uint32_t)i * 16u;
        int dx = (kso_sin32(a) * 6) / 127;
        int dy = (kso_sin32(a + 8u) * 6) / 127;
        kso_line(c, cx, 78, cx + dx, 78 + dy, true);
        kso_fill_circle(c, cx, 78, 1, true);
    }
    kso_hline(c, 24, 78, 16, true);

    /* ON AIR breathes through a Bayer ramp instead of a binary blink. */
    draw_text_fade_centered(c, 32, 98, "ON AIR", breathe_level(s->now_ms));

    char k[24];
    at = 0;
    at = put_str(k, 24, at, "KEYS ");
    at = put_u32(k, 24, at, (s->left_presses + s->right_presses) % 100000u);
    kso_draw_text_centered(c, 32, 118, k, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* three stacked bands: LAYER / KEY / LOCKS, live band gets an outer ring
     * (continuous cycle: linear, 700 ms per band — a multiple of 100 ms) */
    static const char *labels[3] = { "LAYER", "KEY", "LOCKS" };
    int active = (int)((s->now_ms / 700u) % 3u);
    for (int b = 0; b < 3; b++) {
        int y = 4 + b * 36;
        kso_rect(c, 2, y, 60, 30, true);
        if (b == active) kso_rect(c, 1, y - 1, 62, 32, true);
        kso_draw_text(c, 6, y + 4, labels[b], true);
        int dash = (int)((s->now_ms / 100u + (uint32_t)b * 2u) % 6u);
        for (int x = 4 + dash; x < 60; x += 6) kso_px(c, x, y + 32, true);
    }

    /* band values with follow-through crossfades */
    char v[11];
    const char *ln = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; ln[i] != '\0' && i < 10; i++) v[i] = ln[i];
    v[i] = '\0';
    band_draw(c, &lay_trk, 32, 20, v, s->now_ms);

    band_draw(c, &key_trk, 30, 56, s->last_key[0] ? s->last_key : "-", s->now_ms);
    /* key-band cursor breathes through a Bayer ramp instead of blinking */
    int level = breathe_level(s->now_ms);
    for (int j = 0; j < 7; j++) {
        for (int k = 0; k < 5; k++) {
            if (fade_hit(52 + k, 56 + j, level)) kso_px(c, 52 + k, 56 + j, true);
        }
    }

    char lk[16];
    put_locks(lk, 16, 0, s->locks);
    band_draw(c, &lock_trk, 32, 92, lk, s->now_ms);

    /* footer: wpm + press total */
    kso_draw_text(c, 2, 116, "WPM", true);
    draw_u32(c, 26, 116, s->wpm);
    kso_draw_text(c, 42, 116, "P", true);
    draw_u32(c, 50, 116, (s->left_presses + s->right_presses) % 1000u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
