// Animation: balanced
/*
 * PoC 28 — "Layer Stack" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the stack performs one-shot eased beats on layer, key and
 * counter changes, then holds still.
 *
 * Left:  four stacked layer rows (L0..L3). The active row is a filled pill
 *        showing the current layer name with a ">" marker; below the stack
 *        the active layer index as a big digit.
 * Right: current layer name (marquee if longer than the pill), layer index,
 *        total switches seen (all presses on both halves) and hint lines.
 *
 * Motion: ease-out family for every entrance; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the active row — on each layer change it dips 1 px for
 *                  100 ms (anticipation), then its fill grows from the
 *                  centre on an ease-out over 200 ms; the ">" marker lands
 *                  100 ms after the fill completes (follow-through).
 *         Support: the big ACTIVE digit slides up 3 px with a Bayer fade
 *                  over 300 ms; the LYR number and KEY line Bayer-fade in
 *                  100 ms after their changes; the SWITCHES total dips 1 px
 *                  for 100 ms before updating.
 *         Texture: none — the stack holds still between changes.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define LS_DIP_MS    100u
#define LS_FILL_MS   200u
#define LS_DIGIT_MS  300u
#define LS_FADE_MS   200u
#define LS_DELAY_MS  100u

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

/* Decimal into buf (>= 11 bytes); return digit count. */
static int u32_into(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) { buf[0] = '0'; return 1; }
    while (v > 0u) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    for (int k = 0; k < n; k++) buf[k] = tmp[n - 1 - k];
    return n;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = u32_into(buf, v);
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

/* One glyph at `scale`; level 0..16 gates every pixel through the Bayer
 * dither (16 = solid paint, 0 = no paint). */
static void draw_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        int px = x + col * scale + sx;
                        int py = y + row * scale + sy;
                        if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                    }
                }
            }
        }
    }
}

static void draw_big(kso_canvas_t *c, int x, int y, const char *t, int scale, int level) {
    for (; *t; t++, x += 6 * scale) draw_big_char(c, x, y, *t, scale, level);
}

/* Layer-change clock shared by both halves. */
static struct {
    int active;
    uint32_t ms;
    uint8_t primed;
} lay;

/* Key-change clock for the KEY line follow-through. */
static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

/* Total-change clock for the SWITCHES anticipation dip. */
static struct {
    uint32_t cur;
    uint32_t prev;
    uint32_t ms;
    uint8_t primed;
} tot;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

/* One layer row: frac 0 = outline, 256 = filled pill + ">", partial = the
 * fill grows from the centre on an ease-out. */
static void layer_row(kso_canvas_t *c, int y, int frac, const char *label, bool marker) {
    if (frac <= 0) {
        kso_round_rect(c, 2, y, 60, 15, 4, true);
        kso_draw_text(c, 6, y + 4, label, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, 2, y, 60, 15, 4, true);
        kso_draw_text(c, 6, y + 4, label, false);
        if (marker) kso_draw_text(c, 54, y + 4, ">", false);
        return;
    }
    kso_round_rect(c, 2, y, 60, 15, 4, true);
    int w = (60 * frac) / 256;
    kso_fill_rect(c, 2 + (60 - w) / 2, y + 2, w, 11, true);
    kso_draw_text(c, 6, y + 4, label, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STACK", true);

    int active = s->layer > 3u ? 3 : (int)s->layer;
    if (lay.primed == 0u || lay.active != active) {
        lay.active = active;
        lay.ms = s->now_ms;
        lay.primed = 1u;
    }
    uint32_t age = s->now_ms - lay.ms;

    for (int i = 0; i < 4; i++) {
        int y = 14 + i * 20;                    /* 14, 34, 54, 74 */
        char lab[9];
        if (i == active) {
            const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
            int k = 0;
            while (nm[k] && k < 8) { lab[k] = nm[k]; k++; }
            lab[k] = '\0';
            /* Hero: 100 ms dip, then the fill grows from the centre over
             * 200 ms; the ">" marker lands 100 ms after the fill. */
            int frac = 256;
            int dy = 0;
            bool marker = true;
            if (age < LS_DIP_MS) { frac = 0; dy = 1; marker = false; }
            else if (age < LS_DIP_MS + LS_FILL_MS) {
                frac = ease_out((int)((age - LS_DIP_MS) * 256u / LS_FILL_MS));
                marker = false;
            } else if (age < LS_DIP_MS + LS_FILL_MS + LS_DELAY_MS) {
                marker = false;
            }
            layer_row(c, y + dy, frac, lab, marker);
        } else {
            lab[0] = 'L';
            lab[1] = (char)('0' + i);
            lab[2] = '\0';
            layer_row(c, y, 0, lab, false);
        }
    }

    kso_hline(c, 2, 94, 60, true);
    kso_draw_text(c, 2, 100, "ACTIVE", true);
    /* Support: the big digit slides up 3 px with a Bayer fade over 300 ms. */
    char d[2] = { (char)('0' + active), '\0' };
    int dy = 0, level = 16;
    if (age < LS_DIGIT_MS) {
        int p = ease_out((int)(age * 256u / LS_DIGIT_MS));
        dy = ((256 - p) * 3) / 256;
        level = (p * 16) / 256;
    }
    draw_big(c, 44, 98 + dy, d, 3, level);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "INFO", true);

    /* Layer name, scrolling only if wider than the screen. */
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 12, nm, 0u, true);

    kso_hline(c, 2, 26, 60, true);

    uint32_t age = lay.primed ? s->now_ms - lay.ms : 1000u;

    /* LYR number: Bayer-fades in 100 ms after a layer change. */
    kso_draw_text(c, 2, 34, "LYR", true);
    char lbuf[11];
    int ln = u32_into(lbuf, s->layer);
    lbuf[ln] = '\0';
    if (age < LS_DELAY_MS) {
        /* hold: nothing new yet — draw the digits solid once settled */
        if (age >= LS_DELAY_MS + LS_FADE_MS) kso_draw_text(c, 20, 34, lbuf, true);
    } else if (age < LS_DELAY_MS + LS_FADE_MS) {
        int p = ease_out((int)((age - LS_DELAY_MS) * 256u / LS_FADE_MS));
        draw_text_fade(c, 20, 34, lbuf, (p * 16) / 256);
    } else {
        kso_draw_text(c, 20, 34, lbuf, true);
    }

    /* Switches seen = every key press on both halves, saturated for int32.
     * Anticipation: dips 1 px for 100 ms before updating. */
    uint32_t total = s->left_presses + s->right_presses;
    if (tot.primed == 0u || tot.cur != total) {
        tot.prev = tot.primed ? tot.cur : total;
        tot.cur = total;
        tot.ms = s->now_ms;
        tot.primed = 1u;
    }
    uint32_t tage = s->now_ms - tot.ms;
    kso_draw_text(c, 2, 48, "SWITCHES", true);
    draw_u32(c, 2, 58 + (tage < 100u ? 1 : 0),
             (tage < 100u ? tot.prev : tot.cur) > 99999u ? 99999u
             : (tage < 100u ? tot.prev : tot.cur));

    kso_hline(c, 2, 70, 60, true);

    /* Hint lines. */
    kso_draw_text(c, 2, 78, s->layer >= 3u ? "TOP LAYER" : "MORE ABOVE", true);
    kso_draw_text(c, 2, 90, "MO HOLDS", true);
    kso_draw_text(c, 2, 102, "TG TOGGLES", true);

    kso_hline(c, 2, 112, 60, true);
    /* KEY line: Bayer-fades in 100 ms after a key change (follow-through). */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    kso_draw_text(c, 2, 118, "KEY", true);
    const char *key = s->last_key[0] ? s->last_key : "-";
    if (kage < LS_DELAY_MS && key_trk.prev[0] != '\0') {
        kso_draw_text(c, 26, 118, key_trk.prev, true);
    } else if (kage < LS_DELAY_MS + LS_FADE_MS) {
        int p = ease_out((int)((kage - LS_DELAY_MS) * 256u / LS_FADE_MS));
        draw_text_fade(c, 26, 118, key, (p * 16) / 256);
    } else {
        kso_draw_text(c, 26, 118, key, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
