// Animation: events
/*
 * PoC 311 — "Layer Window" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: nothing here reads now_ms, so a frame is a pure function of the
 * snapshot and only a layer, modifier, lock or counter change repaints it.
 * Four rows are a sliding window over an eight-layer stack; the window follows
 * the active layer but always shows four rows, so the active row can never be
 * scrolled out of sight and the composition never jumps.
 *
 * Left:  four rounded layer rows, the active row filled with a knocked-out
 *        label, a ">" marker and a margin bracket, the window range below.
 * Right: layer-name pill, PRESSES total at 3x with L/R counts at 2x, a big L<n>
 *        token, and a hint line that prefers a held modifier over the last key.
 */
#include "oled_canvas.h"

#define LAYERS   8
#define ROW_X    12
#define ROW_W    50
#define ROW_H    22
#define ROW_Y    14
#define ROW_STEP 26

/* 5x7 text scaled by `scale`, centred on cx. */
static void draw_scaled_text(kso_canvas_t *c, int cx, int y, const char *text, int scale, bool on) {
    int n = 0;
    while (text[n] != '\0' && n < 6) n++;
    if (n == 0) return;
    int x0 = cx - (n * 6 - 1) * scale / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)text[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, on);
                }
            }
        }
    }
}

/* "L<n>" for one layer number; returns its length. */
static int num_layer(char *dst, uint8_t layer) {
    int n = 0;
    dst[n++] = 'L';
    if (layer >= 10u) dst[n++] = (char)('0' + (layer / 10u) % 10u);
    dst[n++] = (char)('0' + layer % 10u);
    dst[n] = '\0';
    return n;
}

/* Two digits of v, so both split counters line up under the total. */
static char *two_digit(char *dst, uint32_t v) {
    if (v > 99u) v = 99u;
    dst[0] = (char)('0' + (v / 10u) % 10u);
    dst[1] = (char)('0' + v % 10u);
    dst[2] = '\0';
    return dst;
}

/* The session total at 3x, leading zeros dropped like a counter would. */
static void draw_total(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char text[5];
    if (v > 999u) v = 999u;
    text[0] = (char)('0' + (v / 100u) % 10u);
    text[1] = (char)('0' + (v / 10u) % 10u);
    text[2] = (char)('0' + v % 10u);
    text[3] = '\0';
    const char *start = text[0] == '0' ? text + 1 : text;
    if (start[0] == '0' && start[1] != '\0') start++;
    draw_scaled_text(c, cx, y, start, 3, true);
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

/* The live row carries the layer name, the others only their number. */
static void label_of(char *dst, int cap, uint8_t layer, const char *name, int max_w) {
    if (name[0] != '\0') fit_copy(dst, cap, name, max_w);
    else num_layer(dst, layer);
}

/* One held modifier name, CTRL first. */
static const char *mod_name(uint8_t mods) {
    if (mods & KSO_MOD_CTRL) return "CTRL";
    if (mods & KSO_MOD_SHIFT) return "SHFT";
    if (mods & KSO_MOD_ALT) return "ALT";
    if (mods & KSO_MOD_GUI) return "GUI";
    return "";
}

/* One hint line. A held modifier outranks the last key, because the modifier
   decides what the next key will do; the key shows only when nothing is held. */
static void hint_line(char *dst, int cap, const kso_state_t *s) {
    const char *mod = mod_name(s->mods);
    const char *head = mod[0] != '\0' ? "MOD " : "KEY ";
    const char *tail = mod[0] != '\0' ? mod
                     : (s->last_key[0] != '\0' ? s->last_key : "----");
    char body[12];
    int n = 0;
    for (int i = 0; head[i] != '\0' && n < cap - 1; i++) dst[n++] = head[i];
    dst[n] = '\0';
    fit_copy(body, (int)sizeof body, tail, (int)KSO_WIDTH - 2 - kso_text_width(dst));
    for (int i = 0; body[i] != '\0' && n < cap - 1; i++) dst[n++] = body[i];
    dst[n] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int active = s->layer < LAYERS ? (int)s->layer : LAYERS - 1;
    int start = active - 1;
    if (start < 0) start = 0;
    if (start > LAYERS - 4) start = LAYERS - 4;

    kso_draw_text_centered(c, 32, 2, "LAYER", true);

    /* margin bracket: the window edge the active row hangs off */
    kso_vline(c, 8, ROW_Y + 2, 3 * ROW_STEP + ROW_H - 4, true);
    kso_hline(c, 6, ROW_Y + 2, 3, true);
    kso_hline(c, 6, ROW_Y + 3 * ROW_STEP + ROW_H - 2, 3, true);

    for (int i = 0; i < 4; i++) {
        int layer = start + i;
        int y = ROW_Y + i * ROW_STEP;
        char label[10];
        bool on = layer == active;
        label_of(label, (int)sizeof label, (uint8_t)layer, on ? s->layer_name : "", ROW_W - 8);
        if (on) {
            kso_fill_round_rect(c, ROW_X, y, ROW_W, ROW_H, 5, true);
            kso_draw_text_centered(c, ROW_X + ROW_W / 2, y + 7, label, false);
            kso_draw_char(c, 1, y + 7, '>', true);
        } else {
            kso_round_rect(c, ROW_X, y, ROW_W, ROW_H, 5, true);
            kso_draw_text_centered(c, ROW_X + ROW_W / 2, y + 7, label, true);
        }
    }

    /* window range: the four layer numbers those rows stand for */
    char range[10];
    int at = num_layer(range, (uint8_t)start);
    range[at++] = '-';
    num_layer(range + at, (uint8_t)(start + 3));
    kso_draw_text_centered(c, 32, 118, range, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char token[10];
    char pair[3];
    int layer = s->layer < LAYERS ? (int)s->layer : LAYERS - 1;

    /* name pill: the live layer name knocked out of a filled plate */
    kso_fill_round_rect(c, 2, 3, 60, 14, 5, true);
    label_of(token, (int)sizeof token, (uint8_t)layer, s->layer_name, 52);
    kso_draw_text_centered(c, 32, 7, token, false);

    kso_draw_text_centered(c, 32, 21, "PRESSES", true);
    draw_total(c, 32, 30, s->left_presses + s->right_presses);

    /* the split runs under the total, one row per half, both at 2x */
    kso_draw_char(c, 5, 57, 'L', true);
    draw_scaled_text(c, 36, 54, two_digit(pair, s->left_presses), 2, true);
    kso_draw_char(c, 5, 75, 'R', true);
    draw_scaled_text(c, 36, 72, two_digit(pair, s->right_presses), 2, true);

    /* big layer token */
    num_layer(token, (uint8_t)layer);
    kso_fill_round_rect(c, 8, 92, 48, 20, 6, true);
    draw_scaled_text(c, 32, 96, token, 2, false);

    char hint[16];
    hint_line(hint, (int)sizeof hint, s);
    kso_draw_text_centered(c, 32, 118, hint, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
