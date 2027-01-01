// Animation: balanced
/*
 * PoC — "Keymap Schematic" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the schematic performs one-shot eased beats on key presses
 * and status changes, then holds still. Both halves draw the schematic of
 * THAT half of the split keyboard: a 6x5 grid of 9x9 rounded key cells with
 * 2 px gaps (spans the full 64 px width) plus a 2-key thumb cluster dropped
 * below on the inner edge. The right half mirrors the columns and the thumb
 * cluster.
 *
 * last_key is mapped to one of the 32 cells by a small FNV-1a string hash,
 * so the same key always lands in the same cell (mirrored on the right).
 * With no key yet nothing is highlighted and a dashed READY hint chip shows
 * instead.
 *
 * Left:  layer pill (filled number badge + layer_name) and four mod LED
 *        cells (C/S/A/G).
 * Right: small WPM line and L/R press counters.
 *
 * Motion: ease-out family for every entrance; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the pressed key's cell — it dips 1 px for 100 ms
 *                  (anticipation), then its fill grows from the centre on an
 *                  ease-out over 200 ms; the previous key's cell Bayer-fades
 *                  out over 200 ms on the same beat.
 *         Support: the status chip text fades in 100 ms after the cell lands
 *                  (follow-through); modifier LEDs pop in on a 100 ms
 *                  stagger (400 ms total); the layer badge Bayer-fades on
 *                  layer changes.
 *         Texture: none — the schematic holds still between presses.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define KM_COLS    6
#define KM_ROWS    5
#define KM_CELLS   (KM_COLS * KM_ROWS)
#define KM_SLOTS   (KM_CELLS + 2)   /* grid + two thumb keys */
#define KM_CELL    9
#define KM_PITCH   (KM_CELL + 2)    /* 9 px cell + 2 px gap */
#define KM_GRID_Y  30
#define KM_THUMB_Y 87              /* thumb cluster dropped 4 px below grid */

#define KM_DIP_MS     100u
#define KM_POP_MS     200u
#define KM_CHIP_MS    300u   /* follow-through: 100 ms after the cell lands */
#define KM_FADE_MS    200u
#define KM_STAGGER_MS 100u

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

/* FNV-1a over the key name: one fixed cell per key, both halves agree. */
static uint32_t key_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (const char *p = s; *p != '\0'; p++) {
        h ^= (uint32_t)(unsigned char)*p;
        h *= 16777619u;
    }
    return h;
}

/* Initial letter of the key name, uppercased; '?' if none printable. */
static char key_letter(const kso_state_t *s) {
    for (const char *p = s->last_key; *p != '\0'; p++) {
        unsigned char u = (unsigned char)*p;
        if (u > 32u && u <= 126u) {
            if (u >= (unsigned char)'a' && u <= (unsigned char)'z') {
                u = (unsigned char)(u - (unsigned char)'a' + (unsigned char)'A');
            }
            return (char)u;
        }
    }
    return '?';
}

/* Decimal digits of v, capped at `cap`; returns digit count. */
static int fmt_u32(char *out, uint32_t v, uint32_t cap) {
    if (v > cap) v = cap;
    char tmp[10];
    int n = 0;
    do { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; } while (v != 0u && n < 10);
    int m = 0;
    while (n > 0) out[m++] = tmp[--n];
    out[m] = '\0';
    return m;
}

/* Center t inside [x0, x0+w), truncating on the right if too wide. */
static void draw_center_fit(kso_canvas_t *c, int x0, int w, int y, const char *t, bool on) {
    int n = 0;
    while (t[n] != '\0' && (n + 1) * 6 - 1 <= w - 2) n++;
    int tw = n > 0 ? n * 6 - 1 : 0;
    for (int i = 0; i < n; i++) {
        kso_draw_char(c, x0 + (w - tw) / 2 + i * 6, y, t[i], on);
    }
}

/* Dashed rectangle: idle "no signal yet" styling for the READY hint. */
static void dashed_rect(kso_canvas_t *c, int x, int y, int w, int h) {
    for (int i = 0; i < w; i += 4) kso_hline(c, x + i, y, (w - i >= 3) ? 3 : (w - i), true);
    for (int i = 0; i < w; i += 4) kso_hline(c, x + i, y + h - 1, (w - i >= 3) ? 3 : (w - i), true);
    for (int j = 0; j < h; j += 4) kso_vline(c, x, y + j, (h - j >= 3) ? 3 : (h - j), true);
    for (int j = 0; j < h; j += 4) kso_vline(c, x + w - 1, y + j, (h - j >= 3) ? 3 : (h - j), true);
}

/* Top-left corner of schematic slot i (0..29 grid, 30/31 thumb keys). */
static void cell_pos(bool is_left, int i, int *x, int *y) {
    int col;
    if (i < KM_CELLS) {
        col = i % KM_COLS;
        *y = KM_GRID_Y + (i / KM_COLS) * KM_PITCH;
    } else {
        col = (i == KM_CELLS) ? (KM_COLS - 2) : (KM_COLS - 1);
        *y = KM_THUMB_Y;
    }
    if (!is_left) col = KM_COLS - 1 - col;   /* mirrored half */
    *x = col * KM_PITCH;
}

/* Key-press clock: tracks the highlighted cell and the previous one. */
static struct {
    uint32_t hash;
    int hi;
    int prev_hi;
    uint32_t ms;
    uint8_t primed;
} key_trk;

/* One 9x9 LED cell: frac 0 = outline, 256 = filled with inverted label,
 * partial = the fill grows from the centre on an ease-out. level gates the
 * whole cell through the Bayer dither for fade-outs. */
static void led_cell(kso_canvas_t *c, int x, int y, int frac, char label, int level) {
    if (level <= 0) return;
    if (frac <= 0) {
        kso_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        kso_draw_char(c, x + 2, y + 1, label, true);
        return;
    }
    if (frac >= 256 && level >= 16) {
        kso_fill_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        kso_draw_char(c, x + 2, y + 1, label, false);
        return;
    }
    /* partial fill or fading fill: plain rect gated through the dither */
    int w = (KM_CELL * frac) / 256;
    int h = (KM_CELL * frac) / 256;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int fx = x + (KM_CELL - w) / 2;
    int fy = y + (KM_CELL - h) / 2;
    for (int j = 0; j < KM_CELL; j++) {
        for (int i = 0; i < KM_CELL; i++) {
            bool in_fill = i >= fx - x && i < fx - x + w && j >= fy - y && j < fy - y + h;
            if (in_fill) {
                if (fade_hit(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
            } else if (i == 0 || j == 0 || i == KM_CELL - 1 || j == KM_CELL - 1) {
                kso_px(c, x + i, y + j, true);
            }
        }
    }
    kso_draw_char(c, x + 2, y + 1, label, true);
}

/* The half-schematic: every cell outlined, the active one popping in. */
static void draw_schematic(kso_canvas_t *c, const kso_state_t *s) {
    bool has_key = s->last_key[0] != '\0';
    uint32_t hash = has_key ? key_hash(s->last_key) : 0u;
    int hi = has_key ? (int)(hash % (uint32_t)KM_SLOTS) : -1;
    if (key_trk.primed == 0u || key_trk.hash != hash) {
        key_trk.prev_hi = key_trk.primed ? key_trk.hi : -1;
        key_trk.hash = hash;
        key_trk.hi = hi;
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t age = s->now_ms - key_trk.ms;
    char letter = key_letter(s);

    for (int i = 0; i < KM_SLOTS; i++) {
        int x, y;
        cell_pos(s->is_left, i, &x, &y);
        if (i == hi) {
            /* Hero: 100 ms dip, then the fill grows from the centre. */
            if (age < KM_DIP_MS) {
                kso_round_rect(c, x, y + 1, KM_CELL, KM_CELL, 2, true);
            } else if (age < KM_DIP_MS + KM_POP_MS) {
                int p = ease_out((int)((age - KM_DIP_MS) * 256u / KM_POP_MS));
                led_cell(c, x, y, (KM_CELL * p) / 256 * 256 / KM_CELL, letter, 16);
            } else {
                led_cell(c, x, y, 256, letter, 16);
            }
        } else if (i == key_trk.prev_hi && age < KM_FADE_MS) {
            /* the previous key's cell Bayer-fades out on the same beat */
            int level = 16 - (int)(age * 16u / KM_FADE_MS);
            led_cell(c, x, y, 256, letter, level);
        } else {
            kso_round_rect(c, x, y, KM_CELL, KM_CELL, 2, true);
        }
    }
}

/* Bottom chip: full key name, or a dashed READY hint while idle.
 * Follow-through: the text fades in 100 ms after the cell has landed. */
static void draw_status_chip(kso_canvas_t *c, const kso_state_t *s) {
    if (s->last_key[0] != '\0') {
        kso_round_rect(c, 1, 103, 62, 19, 3, true);
        uint32_t age = key_trk.primed ? s->now_ms - key_trk.ms : 1000u;
        if (age < KM_CHIP_MS) {
            draw_center_fit(c, 2, 60, 109, "...", true);
        } else {
            uint32_t t = age - KM_CHIP_MS;
            if (t > KM_FADE_MS) t = KM_FADE_MS;
            int p = ease_out((int)(t * 256u / KM_FADE_MS));
            char fit[11];
            int n = 0;
            while (s->last_key[n] != '\0' && n < 10) { fit[n] = s->last_key[n]; n++; }
            fit[n] = '\0';
            draw_text_fade_centered(c, 32, 109, fit, (p * 16) / 256);
        }
    } else {
        dashed_rect(c, 1, 103, 62, 19);
        draw_center_fit(c, 2, 60, 109, "READY", true);
    }
}

/* Modifier-LED clock for the staggered pop-ins. */
static struct {
    uint8_t mods;
    uint8_t base;
    uint32_t ms;
    uint8_t primed;
} mod_trk;

static int mod_frac(const kso_state_t *s, int bit, int i) {
    bool on = (s->mods & (uint8_t)(1u << bit)) != 0u;
    if (!on) return 0;
    if (mod_trk.primed == 0u || mod_trk.mods != s->mods) {
        mod_trk.base = mod_trk.primed ? mod_trk.mods : s->mods;
        mod_trk.mods = s->mods;
        mod_trk.ms = s->now_ms;
        mod_trk.primed = 1u;
    }
    bool is_new = (mod_trk.base & (uint8_t)(1u << bit)) == 0u;
    uint32_t age = s->now_ms - mod_trk.ms;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * KM_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= KM_POP_MS) return 256;
    return ease_out((int)(t * 256u / KM_POP_MS));
}

/* Layer-badge clock for the Bayer fade on layer changes. */
static struct {
    uint8_t layer;
    uint32_t ms;
    uint8_t primed;
} lay_trk;

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Layer pill: filled number badge + name; the badge Bayer-fades in over
     * 200 ms after each layer change. */
    if (lay_trk.primed == 0u || lay_trk.layer != s->layer) {
        lay_trk.layer = s->layer;
        lay_trk.ms = s->now_ms;
        lay_trk.primed = 1u;
    }
    uint32_t lage = s->now_ms - lay_trk.ms;
    int badge_level = lage < KM_FADE_MS ? (int)(lage * 16u / KM_FADE_MS) : 16;

    kso_round_rect(c, 1, 1, 62, 13, 4, true);
    for (int j = 0; j < 9; j++) {
        for (int i = 0; i < 13; i++) {
            if (fade_hit(3 + i, 3 + j, badge_level)) kso_px(c, 3 + i, 3 + j, true);
        }
    }
    char ln[4];
    fmt_u32(ln, s->layer, 99u);
    draw_center_fit(c, 3, 13, 4, ln, badge_level < 8);
    const char *lname = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    draw_center_fit(c, 16, 46, 4, lname, true);

    /* Modifier LEDs, one cell per modifier, staggered pop-in */
    led_cell(c, 5, 17, mod_frac(s, 0, 0), 'C', 16);
    led_cell(c, 20, 17, mod_frac(s, 1, 1), 'S', 16);
    led_cell(c, 35, 17, mod_frac(s, 2, 2), 'A', 16);
    led_cell(c, 50, 17, mod_frac(s, 3, 3), 'G', 16);

    draw_schematic(c, s);
    draw_status_chip(c, s);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Small WPM line */
    char wbuf[9];
    int n = 0;
    wbuf[n++] = 'W';
    wbuf[n++] = 'P';
    wbuf[n++] = 'M';
    wbuf[n++] = ' ';
    n += fmt_u32(wbuf + n, s->wpm, 999u);
    wbuf[n] = '\0';
    draw_center_fit(c, 0, 64, 3, wbuf, true);

    /* L/R press counters anchored at the two edges */
    char lbuf[6], rbuf[6];
    lbuf[0] = 'L';
    rbuf[0] = 'R';
    fmt_u32(lbuf + 1, s->left_presses, 9999u);
    fmt_u32(rbuf + 1, s->right_presses, 9999u);
    kso_draw_text(c, 2, 13, lbuf, true);
    kso_draw_text(c, 61 - kso_text_width(rbuf), 13, rbuf, true);

    draw_schematic(c, s);
    draw_status_chip(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
