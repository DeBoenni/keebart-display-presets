// Animation: balanced
/*
 * PoC 50 — "News Ticker" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. The left half pins a fixed WPM band on top and scrolls two
 * status marquees whose text is formatted into one bounded stack buffer per
 * frame; the tape reels spin with now_ms. The right half stacks three
 * labelled bands (layer / key / locks); the live band cycles and a dashed rule
 * marches under each band. Everything is a pure function of now_ms + state.
 *
 * Left:  fixed WPM band, headline marquee (layer | key | locks), second
 *        marquee (mods | wpm | keys), spinning tape reels, ON AIR blink.
 * Right: stacked LAYER / KEY / LOCKS bands with marching dash rules, blinking
 *        cursor on the key band, cycling live-band border, WPM + presses.
 */
#include "oled_canvas.h"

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

    /* headline marquee: layer | key | locks */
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

    /* tape reels with spinning spokes */
    for (int i = 0; i < 2; i++) {
        int cx = i == 0 ? 16 : 48;
        ring(c, cx, 78, 8);
        uint32_t a = s->now_ms / 120u + (uint32_t)i * 16u;
        int dx = (kso_sin32(a) * 6) / 127;
        int dy = (kso_sin32(a + 8u) * 6) / 127;
        kso_line(c, cx, 78, cx + dx, 78 + dy, true);
        kso_fill_circle(c, cx, 78, 1, true);
    }
    kso_hline(c, 24, 78, 16, true);

    kso_draw_text_centered(c, 32, 98,
                           ((s->now_ms / 400u) & 1u) == 0u ? "ON AIR" : "-  --  -", true);

    char k[24];
    at = 0;
    at = put_str(k, 24, at, "KEYS ");
    at = put_u32(k, 24, at, (s->left_presses + s->right_presses) % 100000u);
    kso_draw_text_centered(c, 32, 118, k, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* three stacked bands: LAYER / KEY / LOCKS, live band gets an outer ring */
    static const char *labels[3] = { "LAYER", "KEY", "LOCKS" };
    int active = (int)((s->now_ms / 700u) % 3u);
    for (int b = 0; b < 3; b++) {
        int y = 4 + b * 36;
        kso_rect(c, 2, y, 60, 30, true);
        if (b == active) kso_rect(c, 1, y - 1, 62, 32, true);
        kso_draw_text(c, 6, y + 4, labels[b], true);
        int dash = (int)((s->now_ms / 150u + (uint32_t)b * 2u) % 6u);
        for (int x = 4 + dash; x < 60; x += 6) kso_px(c, x, y + 32, true);
    }

    /* band values */
    char v[11];
    const char *ln = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; ln[i] != '\0' && i < 10; i++) v[i] = ln[i];
    v[i] = '\0';
    kso_draw_text_centered(c, 32, 20, v, true);

    kso_draw_text_centered(c, 30, 56, s->last_key[0] ? s->last_key : "-", true);
    if (((s->now_ms / 300u) & 1u) == 0u) kso_fill_rect(c, 52, 56, 5, 7, true);

    char lk[16];
    put_locks(lk, 16, 0, s->locks);
    kso_draw_text_centered(c, 32, 92, lk, true);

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
