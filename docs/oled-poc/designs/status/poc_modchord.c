// Animation: balanced
/*
 * PoC 931 — "Modifier Chord Constellation" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the constellation performs one-shot eased beats on modifier,
 * key and lock changes, then holds still. Active modifiers make filled nodes
 * and solid traces; inactive modifiers stay dotted. Hash-placed stars give
 * each chord its own constellation instead of four independent chips.
 *
 * Left:  CTRL and SHIFT nodes surround a rounded last-key cap, with traces
 *        converging on it and layer/lock plus trace legends below.
 * Right: ALT and GUI nodes feed the same cap, above a wrapped receipt such
 *        as CTRL+SHIFT / -> ENTER and a compact layer/lock caption.
 *
 * Motion: ease-out family for every entrance; linear only inside the slow
 *         star twinkle (texture loop, per spec).
 *         Hero:    the chord — a newly-held modifier's node pops (radius
 *                  grows on an ease-out over 200 ms, staggered 100 ms per
 *                  node) and its trace draws from the node toward the cap on
 *                  an ease-out over 300 ms; the internode edge completes
 *                  last when both local mods are held.
 *         Support: the keycap label Bayer-fades in 100 ms after a key change
 *                  (follow-through); the receipt text fades in on the same
 *                  rhythm; lock boxes pop on a 100 ms stagger.
 *         Texture: the hash-placed stars twinkle subliminally — a slow sine
 *                  modulates their Bayer dither density.
 *         All durations are multiples of 100 ms.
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

#define MC_POP_MS     200u
#define MC_TRACE_MS   300u
#define MC_STAGGER_MS 100u
#define MC_FADE_MS    200u
#define MC_DELAY_MS   100u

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

/* One 5x7 glyph drawn through a Bayer fade level (0..16). */
static void draw_char_fade(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                int px = x + col;
                int py = y + row;
                if (fade_hit(px, py, level)) kso_px(c, px, py, true);
            }
        }
    }
}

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

static void draw_limited_centered_fade(kso_canvas_t *c, int cx, int y,
                                       const char *text, int max_chars, int level) {
    int n = bounded_len(text, max_chars);
    if (n == 0) return;
    int width = n * 6 - 1;
    int x = cx - width / 2;
    for (int i = 0; i < n; i++) draw_char_fade(c, x + i * 6, y, text[i], level);
}

/* Six glyphs fit the cap; a tilde marks a longer key label. level 0..16
 * gates the label through the Bayer dither for the follow-through fade. */
static void draw_key_label(kso_canvas_t *c, int cx, int y, const char *key,
                           bool on, int level) {
    int n = bounded_len(key, MC_KEY_CHARS + 1);
    if (n == 0) {
        if (level >= 16) kso_draw_text_centered(c, cx, y, "KEY", on);
        else draw_limited_centered_fade(c, cx, y, "KEY", 3, level);
    } else if (n > MC_KEY_CHARS) {
        char short_label[MC_KEY_CHARS + 1];
        for (int i = 0; i < MC_KEY_CHARS - 1; i++) short_label[i] = key[i];
        short_label[MC_KEY_CHARS - 1] = '~';
        short_label[MC_KEY_CHARS] = '\0';
        if (level >= 16) kso_draw_text_centered(c, cx, y, short_label, on);
        else draw_limited_centered_fade(c, cx, y, short_label, MC_KEY_CHARS, level);
    } else {
        if (level >= 16) draw_limited_centered(c, cx, y, key, MC_KEY_CHARS, on);
        else draw_limited_centered_fade(c, cx, y, key, MC_KEY_CHARS, level);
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

/* Node: frac 0 = dotted, 256 = filled ring, partial = radius grows on an
 * ease-out (staggered pop-in). */
static void draw_node(kso_canvas_t *c, int x, int y, int frac) {
    if (frac <= 0) {
        dotted_circle(c, x, y, 4);
        return;
    }
    int r = (4 * frac) / 256;
    if (r < 1) r = 1;
    kso_fill_circle(c, x, y, r, true);
    if (r > 2) kso_fill_circle(c, x, y, r - 2, false);
    kso_px(c, x, y, true);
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

/* Stars twinkle subliminally (texture): a slow sine modulates their Bayer
 * dither density — never a hard on/off blink. */
static void draw_stars(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t seed = chord_seed(s);
    for (uint32_t i = 0; i < 16u; i++) {
        uint32_t h = i * 2654435761u + 97u + seed;
        int x = 2 + (int)((h >> 24) % 60u);
        int y = 27 + (int)((h >> 16) % 43u);
        if ((h & 3u) == 0u) continue;
        int level = 8 + (kso_sin32(s->now_ms / 500u + h) * 6) / 127;
        if (fade_hit(x, y, level)) kso_px(c, x, y, true);
        if ((h & 16u) != 0u) {
            if (fade_hit(x - 1, y, level)) kso_px(c, x - 1, y, true);
            if (fade_hit(x + 1, y, level)) kso_px(c, x + 1, y, true);
            if (fade_hit(x, y - 1, level)) kso_px(c, x, y - 1, true);
            if (fade_hit(x, y + 1, level)) kso_px(c, x, y + 1, true);
        }
    }
}

/* Clear the cap interior after tracing, then restore its rounded rim. */
static void draw_keycap(kso_canvas_t *c, const char *key, int level) {
    kso_fill_round_rect(c, MC_CAP_X + 1, MC_CAP_Y + 1,
                        MC_CAP_W - 2, MC_CAP_H - 2, 4, false);
    kso_round_rect(c, MC_CAP_X, MC_CAP_Y, MC_CAP_W, MC_CAP_H, 5, true);
    draw_key_label(c, MC_CAP_CX, MC_CAP_Y + 8, key, true, level);
}

/* Trace: inactive = dotted; active = solid, drawn progressively from the
 * node toward the cap while p < 256 (ease-out grow). */
static void draw_trace(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                       bool active, int p) {
    if (!active) {
        dotted_line(c, x0, y0, x1, y1);
        return;
    }
    if (p >= 256) {
        kso_line(c, x0, y0, x1, y1, true);
        return;
    }
    if (p <= 0) return;
    int ex = x0 + (x1 - x0) * p / 256;
    int ey = y0 + (y1 - y0) * p / 256;
    kso_line(c, x0, y0, ex, ey, true);
}

/* Change clocks shared by both halves. */
static struct {
    uint8_t mods, base;
    uint32_t ms;
    uint8_t primed;
} mc_mods;

static struct {
    uint8_t locks, base;
    uint32_t ms;
    uint8_t primed;
} mc_locks;

static struct {
    char key[33];
    uint32_t ms;
    uint8_t primed;
} mc_key;

static struct {
    uint8_t mods;
    char key[33];
    uint32_t ms;
    uint8_t primed;
} mc_rcpt;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void mc_update(const kso_state_t *s) {
    if (mc_mods.primed == 0u || mc_mods.mods != s->mods) {
        mc_mods.base = mc_mods.primed ? mc_mods.mods : s->mods;
        mc_mods.mods = s->mods;
        mc_mods.ms = s->now_ms;
        mc_mods.primed = 1u;
    }
    if (mc_locks.primed == 0u || mc_locks.locks != s->locks) {
        mc_locks.base = mc_locks.primed ? mc_locks.locks : s->locks;
        mc_locks.locks = s->locks;
        mc_locks.ms = s->now_ms;
        mc_locks.primed = 1u;
    }
    if (mc_key.primed == 0u || strcmp(mc_key.key, s->last_key) != 0) {
        copy_str(mc_key.key, s->last_key);
        mc_key.ms = s->now_ms;
        mc_key.primed = 1u;
    }
    if (mc_rcpt.primed == 0u || mc_rcpt.mods != s->mods ||
        strcmp(mc_rcpt.key, s->last_key) != 0) {
        mc_rcpt.mods = s->mods;
        copy_str(mc_rcpt.key, s->last_key);
        mc_rcpt.ms = s->now_ms;
        mc_rcpt.primed = 1u;
    }
}

/* frac for a newly-active bit: pop in on its 100 ms stagger slot over
 * 200 ms; settled bits snap to 256. */
static int mc_frac(uint8_t now_bits, uint8_t base_bits, uint8_t bit,
                   uint32_t age, int i) {
    bool on = (now_bits & bit) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & bit) == 0u;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * MC_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= MC_POP_MS) return 256;
    return ease_out((int)(t * 256u / MC_POP_MS));
}

/* Trace progress for node slot i: newly-active traces grow from the node
 * on an ease-out over 300 ms, starting 100 ms after the node's pop. */
static int mc_trace_p(uint8_t now_bits, uint8_t base_bits, uint8_t bit,
                      uint32_t age, int i) {
    bool on = (now_bits & bit) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & bit) == 0u;
    if (!is_new) return 256;
    uint32_t start = MC_DELAY_MS + (uint32_t)i * MC_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= MC_TRACE_MS) return 256;
    return ease_out((int)(t * 256u / MC_TRACE_MS));
}

/* Draw one half's pair of modifier nodes and their converging traces. */
static void draw_diagram(kso_canvas_t *c, const kso_state_t *s, bool left) {
    unsigned first_bit = left ? KSO_MOD_CTRL : KSO_MOD_ALT;
    unsigned second_bit = left ? KSO_MOD_SHIFT : KSO_MOD_GUI;
    bool first_on = (s->mods & first_bit) != 0u;
    bool second_on = (s->mods & second_bit) != 0u;
    int cap_cy = MC_CAP_Y + MC_CAP_H / 2;
    uint32_t mage = mc_mods.primed ? s->now_ms - mc_mods.ms : 1000u;
    uint32_t kage = mc_key.primed ? s->now_ms - mc_key.ms : 1000u;

    draw_stars(c, s);

    /* Traces grow from each node toward the cap on an ease-out; the
     * internode edge completes last when both local mods are held. */
    int p_first = mc_trace_p(s->mods, mc_mods.base, (uint8_t)first_bit, mage, 0);
    int p_second = mc_trace_p(s->mods, mc_mods.base, (uint8_t)second_bit, mage, 1);
    int p_edge = 256;
    if (first_on && second_on) {
        bool edge_new = (mc_mods.base & first_bit) == 0u ||
                        (mc_mods.base & second_bit) == 0u;
        if (edge_new && mage < 500u) {
            p_edge = mage < 300u ? 0
                   : mage >= 500u ? 256
                   : ease_out((int)((mage - 300u) * 256u / 200u));
        }
    }
    draw_trace(c, MC_LEFT_X, MC_NODE_Y, MC_RIGHT_X, MC_NODE_Y,
               first_on && second_on, p_edge);
    draw_trace(c, MC_LEFT_X, MC_NODE_Y, MC_CAP_CX, cap_cy, first_on, p_first);
    draw_trace(c, MC_RIGHT_X, MC_NODE_Y, MC_CAP_CX, cap_cy, second_on, p_second);

    /* Keycap label Bayer-fades in 100 ms after a key change (follow-through). */
    int label_level = 16;
    if (kage < MC_DELAY_MS) label_level = 0;
    else if (kage < MC_DELAY_MS + MC_FADE_MS) {
        label_level = (int)((kage - MC_DELAY_MS) * 16u / MC_FADE_MS);
    }
    draw_keycap(c, s->last_key, label_level);
    draw_node(c, MC_LEFT_X, MC_NODE_Y,
              mc_frac(s->mods, mc_mods.base, (uint8_t)first_bit, mage, 0));
    draw_node(c, MC_RIGHT_X, MC_NODE_Y,
              mc_frac(s->mods, mc_mods.base, (uint8_t)second_bit, mage, 1));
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

/* Wrap only at a plus sign, keeping both receipt lines at most ten glyphs.
 * The text Bayer-fades in 100 ms after a chord/key change (follow-through). */
static void draw_receipt(kso_canvas_t *c, const kso_state_t *s) {
    char mods_text[MC_MOD_CAP];
    char line[MC_LINE_CAP];
    int len = format_mods(mods_text, s->mods);
    bool wrapped = len > MC_LINE_CAP - 1;
    int panel_h = wrapped ? 37 : 29;

    uint32_t rage = mc_rcpt.primed ? s->now_ms - mc_rcpt.ms : 1000u;
    int level = 16;
    if (rage < MC_DELAY_MS) level = 0;
    else if (rage < MC_DELAY_MS + MC_FADE_MS) {
        level = (int)((rage - MC_DELAY_MS) * 16u / MC_FADE_MS);
    }

    kso_round_rect(c, 1, 72, 62, panel_h, 4, true);
    kso_draw_text_centered(c, 32, 75, "RECEIPT", true);

    if (len == 0) {
        if (level > 0) draw_limited_centered_fade(c, 32, 84, "NO MODS", 7, level);
    } else if (!wrapped) {
        if (level > 0) draw_limited_centered_fade(c, 32, 84, mods_text, MC_LINE_CAP, level);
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
        if (level > 0) draw_limited_centered_fade(c, 32, 84, line, MC_LINE_CAP, level);
        copy_range(line, MC_LINE_CAP, mods_text, split, len - split);
        if (level > 0) draw_limited_centered_fade(c, 32, 93, line, MC_LINE_CAP, level);
    }

    int key_y = wrapped ? 101 : 93;
    kso_draw_text(c, 5, key_y, "->", true);
    if (level > 0) draw_key_label(c, 42, key_y, s->last_key, true, level);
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

/* N=Num, C=Caps, S=Scroll, W=Caps Word; filled boxes are active locks.
 * Newly-set boxes pop in on a 100 ms stagger. */
static void draw_locks(kso_canvas_t *c, const kso_state_t *s, int y) {
    kso_draw_text(c, 2, y + 1, "LOCKS", true);
    uint32_t lage = mc_locks.primed ? s->now_ms - mc_locks.ms : 1000u;
    for (int i = 0; i < 4; i++) {
        int x = 32 + i * 8;
        int frac = mc_frac(s->locks, mc_locks.base, (uint8_t)(1u << i), lage, i);
        if (frac <= 0) {
            kso_rect(c, x, y, 7, 9, true);
            kso_draw_char(c, x + 1, y + 1, "NCSW"[i], true);
        } else if (frac >= 256) {
            kso_fill_rect(c, x, y, 7, 9, true);
            kso_draw_char(c, x + 1, y + 1, "NCSW"[i], false);
        } else {
            kso_rect(c, x, y, 7, 9, true);
            int w = (7 * frac) / 256;
            int h = (9 * frac) / 256;
            if (w < 1) w = 1;
            if (h < 1) h = 1;
            kso_fill_rect(c, x + (7 - w) / 2, y + (9 - h) / 2, w, h, true);
            kso_draw_char(c, x + 1, y + 1, "NCSW"[i], true);
        }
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
    draw_locks(c, s, 100);
    draw_trace_legend(c);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_diagram(c, s, false);
    kso_draw_text_centered(c, 32, 2, "MOD CHORD", true);
    kso_draw_text_centered(c, 32, 11, "ALT/GUI", true);
    draw_receipt(c, s);
    draw_layer_caption(c, s, 111);
    draw_locks(c, s, 119);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    mc_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
