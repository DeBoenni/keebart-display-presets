// Animation: events
/*
 * PoC 931 — "Modifier Chord Constellation" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven and stateless: every pixel comes from the current modifier,
 * key, layer and lock snapshot. Active modifiers make filled nodes and solid
 * traces; inactive modifiers stay dotted. Hash-placed stars give each chord
 * its own constellation instead of four independent chips. There is no clock
 * or retained simulation state, so repeated events redraw the same frame.
 *
 * Left:  CTRL and SHIFT nodes surround a rounded last-key cap, with traces
 *        converging on it and layer/lock plus trace legends below.
 * Right: ALT and GUI nodes feed the same cap, above a wrapped receipt such
 *        as CTRL+SHIFT / -> ENTER and a compact layer/lock caption.
 */
#include "oled_canvas.h"

#define MC_CAP_X 13
#define MC_CAP_Y 42
#define MC_CAP_W 38
#define MC_CAP_H 24
#define MC_CAP_CX 32
#define MC_NODE_Y 32
#define MC_LEFT_X 14
#define MC_RIGHT_X 50
#define MC_KEY_CHARS 6
#define MC_MOD_CAP 19
#define MC_LINE_CAP 11

/* Bounded text keeps state labels from running outside their panels. */
static int bounded_len(const char *text, int max_chars) {
    int n = 0;
    while (n < max_chars && text[n] != '\0') n++;
    return n;
}

static void draw_limited_centered(kso_canvas_t *c, int cx, int y,
                                  const char *text, int max_chars, bool on) {
    int n = bounded_len(text, max_chars);
    if (n == 0) return;
    int width = n * 6 - 1;
    int x = cx - width / 2;
    for (int i = 0; i < n; i++) kso_draw_char(c, x + i * 6, y, text[i], on);
}

/* Six glyphs fit the cap; a tilde marks a longer key label. */
static void draw_key_label(kso_canvas_t *c, int cx, int y, const char *key, bool on) {
    int n = bounded_len(key, MC_KEY_CHARS + 1);
    if (n == 0) {
        kso_draw_text_centered(c, cx, y, "KEY", on);
    } else if (n > MC_KEY_CHARS) {
        char short_label[MC_KEY_CHARS + 1];
        for (int i = 0; i < MC_KEY_CHARS - 1; i++) short_label[i] = key[i];
        short_label[MC_KEY_CHARS - 1] = '~';
        short_label[MC_KEY_CHARS] = '\0';
        kso_draw_text_centered(c, cx, y, short_label, on);
    } else {
        draw_limited_centered(c, cx, y, key, MC_KEY_CHARS, on);
    }
}

/* Dotted traces use the same endpoints as solid traces, without a second API. */
static void dotted_line(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    int steps = ax > ay ? ax : ay;
    if (steps == 0) {
        kso_px(c, x0, y0, true);
        return;
    }
    for (int i = 0; i <= steps; i += 2) {
        kso_px(c, x0 + dx * i / steps, y0 + dy * i / steps, true);
    }
}

/* Eight sine-table samples make a dotted small-circle node. */
static void dotted_circle(kso_canvas_t *c, int cx, int cy, int r) {
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t phase = i * 4u;
        int dx = kso_sin32(phase + 8u) * r / 127;
        int dy = kso_sin32(phase) * r / 127;
        kso_px(c, cx + dx, cy + dy, true);
    }
}

static void draw_node(kso_canvas_t *c, int x, int y, bool active) {
    if (active) {
        kso_fill_circle(c, x, y, 4, true);
        kso_fill_circle(c, x, y, 2, false);
        kso_px(c, x, y, true);
    } else {
        dotted_circle(c, x, y, 4);
    }
}

/* Mix the chord and a few key characters into a stable star-field seed. */
static uint32_t chord_seed(const kso_state_t *s) {
    uint32_t seed = (uint32_t)s->mods * 2654435761u +
                    (uint32_t)s->layer * 97u + (uint32_t)s->locks * 313u;
    for (int i = 0; i < 4; i++) {
        seed ^= (uint32_t)(unsigned char)s->last_key[i] << (i * 3);
        seed *= 16777619u;
    }
    return seed;
}

static void draw_stars(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t seed = chord_seed(s);
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t h = i * 2654435761u + 97u + seed;
        int x = 2 + (int)((h >> 24) % 60u);
        int y = 27 + (int)((h >> 16) % 43u);
        if ((h & 3u) == 0u) continue;
        kso_px(c, x, y, true);
        if ((h & 16u) != 0u) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* Clear the cap interior after tracing, then restore its rounded rim. */
static void draw_keycap(kso_canvas_t *c, const char *key) {
    kso_fill_round_rect(c, MC_CAP_X + 1, MC_CAP_Y + 1,
                        MC_CAP_W - 2, MC_CAP_H - 2, 4, false);
    kso_round_rect(c, MC_CAP_X, MC_CAP_Y, MC_CAP_W, MC_CAP_H, 5, true);
    draw_key_label(c, MC_CAP_CX, MC_CAP_Y + 8, key, true);
}

static void draw_trace(kso_canvas_t *c, int x0, int y0, int x1, int y1, bool active) {
    if (active) kso_line(c, x0, y0, x1, y1, true);
    else dotted_line(c, x0, y0, x1, y1);
}

/* Draw one half's pair of modifier nodes and their converging traces. */
static void draw_diagram(kso_canvas_t *c, const kso_state_t *s, bool left) {
    unsigned first_bit = left ? KSO_MOD_CTRL : KSO_MOD_ALT;
    unsigned second_bit = left ? KSO_MOD_SHIFT : KSO_MOD_GUI;
    bool first_on = (s->mods & first_bit) != 0u;
    bool second_on = (s->mods & second_bit) != 0u;
    int cap_cy = MC_CAP_Y + MC_CAP_H / 2;

    draw_stars(c, s);

    /* The internode edge completes a triangle when both local mods are held. */
    draw_trace(c, MC_LEFT_X, MC_NODE_Y, MC_RIGHT_X, MC_NODE_Y,
               first_on && second_on);
    draw_trace(c, MC_LEFT_X, MC_NODE_Y, MC_CAP_CX, cap_cy, first_on);
    draw_trace(c, MC_RIGHT_X, MC_NODE_Y, MC_CAP_CX, cap_cy, second_on);

    draw_keycap(c, s->last_key);
    draw_node(c, MC_LEFT_X, MC_NODE_Y, first_on);
    draw_node(c, MC_RIGHT_X, MC_NODE_Y, second_on);
    kso_draw_text_centered(c, MC_LEFT_X, 20, left ? "CTRL" : "ALT", true);
    kso_draw_text_centered(c, left ? 49 : MC_RIGHT_X, 20,
                           left ? "SHIFT" : "GUI", true);
}

static void append_text(char *dst, int cap, int *len, const char *src) {
    while (*src != '\0' && *len < cap - 1) {
        dst[*len] = *src;
        (*len)++;
        src++;
    }
    dst[*len] = '\0';
}

static void append_mod(char *dst, int cap, int *len, const char *name) {
    if (*len > 0) append_text(dst, cap, len, "+");
    append_text(dst, cap, len, name);
}

/* The largest possible string is CTRL+SHIFT+ALT+GUI (18 characters). */
static int format_mods(char *dst, uint8_t mods) {
    int len = 0;
    dst[0] = '\0';
    if ((mods & KSO_MOD_CTRL) != 0u) append_mod(dst, MC_MOD_CAP, &len, "CTRL");
    if ((mods & KSO_MOD_SHIFT) != 0u) append_mod(dst, MC_MOD_CAP, &len, "SHIFT");
    if ((mods & KSO_MOD_ALT) != 0u) append_mod(dst, MC_MOD_CAP, &len, "ALT");
    if ((mods & KSO_MOD_GUI) != 0u) append_mod(dst, MC_MOD_CAP, &len, "GUI");
    return len;
}

static void copy_range(char *dst, int cap, const char *src, int start, int count) {
    if (count > cap - 1) count = cap - 1;
    for (int i = 0; i < count; i++) dst[i] = src[start + i];
    dst[count] = '\0';
}

/* Wrap only at a plus sign, keeping both receipt lines at most ten glyphs. */
static void draw_receipt(kso_canvas_t *c, const kso_state_t *s) {
    char mods_text[MC_MOD_CAP];
    char line[MC_LINE_CAP];
    int len = format_mods(mods_text, s->mods);
    bool wrapped = len > MC_LINE_CAP - 1;
    int panel_h = wrapped ? 37 : 29;

    kso_round_rect(c, 1, 72, 62, panel_h, 4, true);
    kso_draw_text_centered(c, 32, 75, "RECEIPT", true);

    if (len == 0) {
        kso_draw_text_centered(c, 32, 84, "NO MODS", true);
    } else if (!wrapped) {
        kso_draw_text_centered(c, 32, 84, mods_text, true);
    } else {
        int split = -1;
        for (int i = 1; i < len; i++) {
            if (mods_text[i] == '+' && i <= MC_LINE_CAP - 1 &&
                len - i <= MC_LINE_CAP - 1) {
                split = i;
            }
        }
        if (split < 0) split = MC_LINE_CAP - 1;
        copy_range(line, MC_LINE_CAP, mods_text, 0, split);
        kso_draw_text_centered(c, 32, 84, line, true);
        copy_range(line, MC_LINE_CAP, mods_text, split, len - split);
        kso_draw_text_centered(c, 32, 93, line, true);
    }

    int key_y = wrapped ? 101 : 93;
    kso_draw_text(c, 5, key_y, "->", true);
    draw_key_label(c, 42, key_y, s->last_key, true);
}

/* L<number> plus a bounded layer name; the number handles all uint8 values. */
static void draw_layer_caption(kso_canvas_t *c, const kso_state_t *s, int y) {
    char digits[3];
    int n = 0;
    uint8_t value = s->layer;
    do {
        digits[n++] = (char)('0' + value % 10u);
        value = (uint8_t)(value / 10u);
    } while (value != 0u && n < 3);

    kso_draw_char(c, 2, y, 'L', true);
    for (int i = 0; i < n; i++) {
        kso_draw_char(c, 8 + i * 6, y, digits[n - 1 - i], true);
    }
    draw_limited_centered(c, 44, y, s->layer_name[0] ? s->layer_name : "BASE", 6, true);
}

/* N=Num, C=Caps, S=Scroll, W=Caps Word; filled boxes are active locks. */
static void draw_locks(kso_canvas_t *c, uint8_t locks, int y) {
    kso_draw_text(c, 2, y + 1, "LOCKS", true);
    for (int i = 0; i < 4; i++) {
        int x = 32 + i * 8;
        bool on = (locks & (uint8_t)(1u << i)) != 0u;
        if (on) kso_fill_rect(c, x, y, 7, 9, true);
        else kso_rect(c, x, y, 7, 9, true);
        kso_draw_char(c, x + 1, y + 1, "NCSW"[i], !on);
    }
}

static void draw_trace_legend(kso_canvas_t *c) {
    kso_draw_text_centered(c, 32, 111, "TRACES", true);
    kso_line(c, 2, 124, 13, 124, true);
    kso_draw_text(c, 17, 121, "ON", true);
    dotted_line(c, 32, 124, 43, 124);
    kso_draw_text(c, 47, 121, "OFF", true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_diagram(c, s, true);
    kso_draw_text_centered(c, 32, 2, "MOD CHORD", true);
    kso_draw_text_centered(c, 32, 11, "CTRL/SHIFT", true);
    kso_draw_text_centered(c, 32, 71, "LAST KEY", true);
    draw_layer_caption(c, s, 88);
    draw_locks(c, s->locks, 100);
    draw_trace_legend(c);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_diagram(c, s, false);
    kso_draw_text_centered(c, 32, 2, "MOD CHORD", true);
    kso_draw_text_centered(c, 32, 11, "ALT/GUI", true);
    draw_receipt(c, s);
    draw_layer_caption(c, s, 111);
    draw_locks(c, s->locks, 119);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
