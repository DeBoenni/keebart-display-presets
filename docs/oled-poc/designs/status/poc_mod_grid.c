// Animation: events
/*
 * PoC 312 — "Mod Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: no now_ms anywhere, so the panel repaints only when a
 * modifier, a lock, the WPM or the last key changes.
 *
 * Left:  a 2x2 grid of CTRL/SHFT/ALT/GUI tiles, filled while that modifier is
 *        held, the HELD count at 2x, and the held set as one token. Three or
 *        four held modifiers collapse to "<n> MODS", because the four names
 *        spelled out are 17 characters and will not fit in 58 px.
 * Right: NUM/CAPS/SCROLL/WORD rows with a filled ON chip against a plain OFF,
 *        a WPM line with its bar, and the last-key chip.
 */
#include "oled_canvas.h"

#define TILE_W 28
#define TILE_H 20

/* Slot label and the state bit each slot reports. */
static const char *const MOD_NAME[4] = { "CTRL", "SHFT", "ALT", "GUI" };
static const uint8_t MOD_BIT[4] = { KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI };
static const char *const LOCK_NAME[4] = { "NUM", "CAPS", "SCROLL", "WORD" };
static const uint8_t LOCK_BIT[4] = { KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD };

static int held_count(uint8_t mods) {
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (mods & MOD_BIT[i]) n++;
    }
    return n;
}

/* Bounded string builder: it never reads or writes past dst[cap - 1]. */
static void put_ch(char *dst, int cap, int *at, char ch) {
    if (*at < cap - 1) dst[(*at)++] = ch;
    dst[*at] = '\0';
}

static void put_str(char *dst, int cap, int *at, const char *src) {
    for (int i = 0; src[i] != '\0'; i++) put_ch(dst, cap, at, src[i]);
}

/* Up to four digits of v, scaled by `scale` and centred on cx. */
static void draw_num(kso_canvas_t *c, int cx, int y, int v, int scale) {
    char rev[4];
    int n = 0;
    if (v < 0) v = 0;
    if (v > 9999) v = 9999;
    if (v == 0) rev[n++] = '0';
    while (v > 0 && n < 4) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    int x0 = cx - (n * 6 - 1) * scale / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)rev[n - 1 - i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

/* Copy src into dst, dropping characters off the tail until it fits max_w px. */
static void fit_copy(char *dst, int cap, const char *src, int max_w) {
    int n = 0;
    while (src[n] != '\0' && n < cap - 1) {
        dst[n] = src[n];
        dst[n + 1] = '\0';
        if (kso_text_width(dst) > max_w) break;
        n++;
    }
    dst[n] = '\0';
}

/* The held set as one token: two names still fit the plate, three or four
   collapse to a count so the token never overflows. */
static void held_token(char *dst, int cap, uint8_t mods) {
    int at = 0;
    int n = held_count(mods);
    dst[0] = '\0';
    if (n == 0) {
        put_str(dst, cap, &at, "NONE");
    } else if (n >= 3) {
        put_ch(dst, cap, &at, (char)('0' + n));
        put_str(dst, cap, &at, " MODS");
    } else {
        for (int i = 0; i < 4; i++) {
            if (!(mods & MOD_BIT[i])) continue;
            if (at > 0) put_ch(dst, cap, &at, '+');
            put_str(dst, cap, &at, MOD_NAME[i]);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    char token[12];

    kso_draw_text_centered(c, 32, 2, "MODS", true);

    /* four tiles: filled while that modifier holds, plain while it does not */
    for (int i = 0; i < 4; i++) {
        int x = 3 + (i & 1) * 30;
        int y = 12 + (i >> 1) * 24;
        if (s->mods & MOD_BIT[i]) {
            kso_fill_round_rect(c, x, y, TILE_W, TILE_H, 4, true);
            kso_draw_text_centered(c, x + TILE_W / 2, y + 7, MOD_NAME[i], false);
        } else {
            kso_round_rect(c, x, y, TILE_W, TILE_H, 4, true);
            kso_draw_text_centered(c, x + TILE_W / 2, y + 7, MOD_NAME[i], true);
        }
    }

    kso_draw_text_centered(c, 32, 62, "HELD", true);
    draw_num(c, 32, 72, held_count(s->mods), 2);

    held_token(token, (int)sizeof token, s->mods);
    kso_fill_round_rect(c, 1, 96, 62, 20, 6, true);
    kso_draw_text_centered(c, 32, 102, token, false);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LOCKS", true);

    /* a filled ON chip against a plain OFF word, so the on state reads first */
    for (int i = 0; i < 4; i++) {
        int y = 14 + i * 14;
        kso_draw_text(c, 2, y, LOCK_NAME[i], true);
        if (s->locks & LOCK_BIT[i]) {
            kso_fill_round_rect(c, 43, y - 2, 19, 11, 3, true);
            kso_draw_text_centered(c, 52, y, "ON", false);
        } else {
            kso_draw_text(c, 45, y, "OFF", true);
        }
    }

    /* WPM line: digits at 2x with the speed bar underneath */
    kso_draw_text(c, 2, 76, "WPM", true);
    draw_num(c, 50, 72, (int)s->wpm, 2);
    int wb = (int)s->wpm / 2;
    if (wb > 56) wb = 56;
    kso_rect(c, 2, 90, 60, 7, true);
    if (wb > 0) kso_fill_rect(c, 4, 92, wb, 3, true);

    /* last-key chip */
    kso_draw_text(c, 2, 102, "LAST", true);
    kso_round_rect(c, 2, 111, 60, 15, 4, true);
    char key[12];
    fit_copy(key, (int)sizeof key, s->last_key[0] != '\0' ? s->last_key : "----", 52);
    kso_draw_text_centered(c, 32, 115, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
