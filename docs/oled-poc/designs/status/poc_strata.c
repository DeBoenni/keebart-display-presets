// Animation: balanced
/*
 * PoC 236 — "Typing Strata" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: one-shot eased beats on each press, then the core holds
 * still. The press total addresses a bounded core window. Once the window is
 * full, one more press moves each old stratum down one slot and stamps a new
 * one at the top. The newest stratum's hatch is also shaped by the current
 * layer and modifier bits.
 *
 * Left:  a full-height geological core with twelve thin, hash-hatched bands,
 *        offset fault segments, jagged vertical cracks, a press counter, and
 *        a drill head stamping the newest band.
 * Right: a 2x magnified current band with a layer-name marquee, the last key
 *        embedded as a fossil, modifier notches, lock flags as mineral
 *        inclusions, compact L/R counters, and modifier chips.
 *
 * Motion: ease-out family for entrances; ease-in for the drill stamp
 *         (accelerate into the strike); linear only inside the press-derived
 *         marquee clock (a loop, per spec).
 *         Hero:    the drill stamp — on each press the head pulls up 2 px
 *                  for 100 ms (anticipation), then strikes down on an
 *                  ease-in over 200 ms as the newest band's hatch Bayer-
 *                  fades in over 300 ms.
 *         Support: the magnified band's hatch crossfades on the same beat;
 *                  the fossil key text Bayer-fades in 100 ms after the press
 *                  (follow-through); modifier chips and lock inclusions pop
 *                  on a 100 ms stagger (400 ms total).
 *         Texture: none beyond the press-clocked marquee — the core holds
 *                  still between presses (restraint).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CORE_X       6
#define CORE_Y       32
#define CORE_W       52
#define CORE_H       96
#define CORE_BANDS   12
#define BAND_H       (CORE_H / CORE_BANDS)

#define MAG_X        2
#define MAG_Y        27
#define MAG_W        60
#define MAG_H        43

#define ST_ANTIC_MS   100u
#define ST_STAMP_MS   200u
#define ST_HATCH_MS   300u
#define ST_FADE_MS    200u
#define ST_DELAY_MS   100u
#define ST_STAGGER_MS 100u
#define ST_POP_MS     200u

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

/* t in [0,256] -> eased [0,256]: gentle start, fast end (spec ease-in). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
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

static const uint8_t MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_LETTERS[4][2] = { "C", "S", "A", "G" };
static const uint8_t LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};
static const char LOCK_NAMES[4][4] = { "NUM", "CAP", "SCR", "CW" };

static uint32_t total_presses(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Integer hash with a high-byte mix for deterministic placement. */
static uint32_t strata_hash(uint32_t n) {
    n = n * 2654435761u + 97u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    return n;
}

/* Seed a visible band from its press ordinal. Old seeds move down one slot
 * when the total advances; the initial offset avoids identical empty bands. */
static uint32_t band_seed(const kso_state_t *s, int band) {
    uint32_t total = total_presses(s);
    uint32_t b = (uint32_t)band;
    uint32_t ordinal = total > b ? total - b : 0u;
    uint32_t n = ordinal + 97u;
    if (total <= b) n += b * 2654435761u;
    return strata_hash(n);
}

/* Five hatch families; only the newest band receives live layer/mod shaping. */
static int band_pattern(const kso_state_t *s, int band, uint32_t seed) {
    uint32_t p = (seed >> 24) % 5u;
    if (band == 0) p = (p + (uint32_t)s->layer + (uint32_t)s->mods) % 5u;
    return (int)p;
}

/* A marquee advance per press keeps this caption clock-free. */
static uint32_t event_clock(const kso_state_t *s) {
    return 900u + total_presses(s) * 65u;
}

/* Each fault block gets a small, seed-dependent vertical displacement. */
static int fault_offset(uint32_t seed, int part) {
    int offset = (int)((seed >> (8 + part * 4)) & 3u) - 1;
    return part == 1 ? offset + 1 : offset;
}

/* Sparse dots, broken horizontals, diagonals, crosshatch, and stipple. */
static bool hatch_pixel(uint32_t seed, int pattern, int x, int y) {
    uint32_t xx = (uint32_t)x;
    uint32_t yy = (uint32_t)y;
    uint32_t h = seed ^ (xx * 2654435761u) ^ (yy * 2246822519u);
    h ^= h >> 15;
    switch (pattern) {
        case 0:
            return (h & 7u) == 0u;
        case 1:
            return ((yy & 1u) == 0u) && ((h & 3u) != 0u);
        case 2:
            return ((xx + yy + (seed & 7u)) & 3u) == 0u;
        case 3:
            return (((xx + yy + (seed & 7u)) & 3u) == 0u) ||
                   (((xx + (127u - (yy & 127u)) + (seed & 7u)) & 7u) == 0u);
        default:
            return (h & 1u) == 0u;
    }
}

static void format_u32(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) {
        tmp[n++] = '0';
    } else {
        while (v > 0u) {
            tmp[n++] = (char)('0' + (v % 10u));
            v /= 10u;
        }
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    format_u32(buf, v);
    kso_draw_text(c, x, y, buf, true);
}

static void draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    format_u32(buf, v);
    kso_draw_text_centered(c, cx, y, buf, true);
}

/* Wrap-safe press age; false when the timestamp is unknown or future. */
static bool press_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

/* Draw one band in three fault blocks, including its offset boundary lines.
 * level 0..16 gates the hatch fill through the Bayer dither so the newest
 * band can fade in after a press. */
static void draw_core_band(kso_canvas_t *c, const kso_state_t *s, int band, int level) {
    uint32_t seed = band_seed(s, band);
    int pattern = band_pattern(s, band, seed);
    int base_y = CORE_Y + band * BAND_H;

    for (int part = 0; part < 3; part++) {
        int x0 = CORE_X + 1 + part * 17;
        int x1 = part == 2 ? CORE_X + CORE_W - 2 : x0 + 16;
        int dy = fault_offset(seed, part);

        for (int yy = 1; yy < BAND_H - 1; yy++) {
            int y = base_y + yy + dy;
            if (y <= CORE_Y || y >= CORE_Y + CORE_H - 1) continue;
            for (int x = x0; x <= x1; x++) {
                if (hatch_pixel(seed, pattern, x - CORE_X, yy + part * 2) &&
                    fade_hit(x, y, level)) {
                    kso_px(c, x, y, true);
                }
            }
        }

        int top = base_y + dy;
        int bottom = base_y + BAND_H - 1 + dy;
        if (top >= CORE_Y && top < CORE_Y + CORE_H) {
            kso_hline(c, x0, top, x1 - x0 + 1, true);
        }
        if (bottom >= CORE_Y && bottom < CORE_Y + CORE_H) {
            kso_hline(c, x0, bottom, x1 - x0 + 1, true);
        }
    }
}

/* Two sine-jagged cracks make the horizontal displacements read as faults. */
static void draw_faults(kso_canvas_t *c, uint32_t total) {
    for (int y = CORE_Y; y < CORE_Y + CORE_H; y++) {
        uint32_t phase = (uint32_t)(y - CORE_Y) / 3u + (total & 7u);
        int f0 = 23 + (kso_sin32(phase) * 2) / 127;
        int f1 = 41 + (kso_sin32(phase + 13u) * 2) / 127;
        kso_px(c, f0, y, false);
        kso_px(c, f0 + 1, y, true);
        kso_px(c, f1, y, false);
        kso_px(c, f1 + 1, y, true);
        if ((y & 3) == 0) {
            kso_px(c, f0 - 1, y, true);
            kso_px(c, f1 + 2, y, true);
        }
    }
}

static void draw_core(kso_canvas_t *c, const kso_state_t *s, int newest_level) {
    for (int band = 0; band < CORE_BANDS; band++) {
        draw_core_band(c, s, band, band == 0 ? newest_level : 16);
    }
    draw_faults(c, total_presses(s));

    /* A stable outer casing with occasional hash-selected edge fragments. */
    kso_vline(c, CORE_X, CORE_Y, CORE_H, true);
    kso_vline(c, CORE_X + CORE_W - 1, CORE_Y, CORE_H, true);
    kso_hline(c, CORE_X, CORE_Y, CORE_W, true);
    kso_hline(c, CORE_X, CORE_Y + CORE_H - 1, CORE_W, true);
    for (int y = CORE_Y + 2; y < CORE_Y + CORE_H - 2; y += 5) {
        uint32_t h = strata_hash((uint32_t)y + total_presses(s));
        if ((h & 3u) == 0u) kso_px(c, CORE_X - 1, y, true);
        if ((h & 4u) == 0u) kso_px(c, CORE_X + CORE_W, y + 1, true);
    }
}

/* The drill is positioned by press parity/phase, not by a free-running clock.
 * Hero beat: on each press the head pulls up 2 px for 100 ms (anticipation),
 * then strikes down on an ease-in over 200 ms. dy shifts the head geometry. */
static void draw_drill(kso_canvas_t *c, const kso_state_t *s, int dy) {
    uint32_t total = total_presses(s);
    int cx = 32 + (kso_sin32(total & 31u) * 2) / 127;

    kso_fill_rect(c, cx - 5, 19 + dy, 10, 5, true);
    kso_rect(c, cx - 8, 24 + dy, 16, 6, true);
    kso_line(c, cx - 5, 30 + dy, cx, 37 + dy, true);
    kso_line(c, cx + 5, 30 + dy, cx, 37 + dy, true);
    kso_vline(c, cx, 30 + dy, 8, true);
    kso_hline(c, cx - 3, 34 + dy, 6, true);

    /* Held mods become teeth; layer chooses the stamp's vertical position. */
    for (int i = 0; i < 4; i++) {
        int x = cx - 6 + i * 4;
        if ((s->mods & MOD_BITS[i]) != 0u) {
            kso_fill_rect(c, x, 25 + dy, 2, 3, true);
        } else {
            kso_px(c, x, 26 + dy, true);
        }
    }
    int stamp_x = 24 + (int)(s->layer % 8u) * 4;
    kso_vline(c, stamp_x, CORE_Y, 4, true);
    kso_px(c, stamp_x, CORE_Y + 4, true);
}

/* Blocky 2x hatch: the same current seed/pattern as the left's newest band.
 * level gates the hatch through the Bayer dither for the press crossfade. */
static void draw_magnified_band(kso_canvas_t *c, const kso_state_t *s, int level,
                                const char *key, int key_level) {
    uint32_t seed = band_seed(s, 0);
    int pattern = band_pattern(s, 0, seed);
    kso_rect(c, MAG_X, MAG_Y, MAG_W, MAG_H, true);

    for (int y = 2; y < MAG_H - 2; y += 2) {
        for (int x = 2; x < MAG_W - 2; x += 2) {
            if (hatch_pixel(seed, pattern, x / 2, y / 2)) {
                for (int sy = 0; sy < 2; sy++) {
                    for (int sx = 0; sx < 2; sx++) {
                        int px = MAG_X + x + sx;
                        int py = MAG_Y + y + sy;
                        if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                    }
                }
            }
        }
    }

    /* Clear a caption strip and cut a fossil-shaped window into the hatch. */
    kso_fill_rect(c, MAG_X + 2, MAG_Y + 3, MAG_W - 4, 10, false);
    kso_draw_text(c, 5, 32, "NOW", true);
    kso_draw_text(c, 38, 32, "L", true);
    draw_u32(c, 44, 32, s->layer);

    kso_fill_round_rect(c, 8, 43, 48, 19, 6, false);
    kso_round_rect(c, 8, 43, 48, 19, 6, true);
    kso_line(c, 12, 46, 16, 43, true);
    kso_line(c, 52, 58, 48, 61, true);
    kso_px(c, 13, 57, true);
    kso_px(c, 51, 47, true);

    /* Fossil key text: Bayer-fades in 100 ms after the press (follow-
     * through); the previous key shows until then. */
    if (key_level > 0) {
        draw_text_fade_centered(c, 32, 49, key, key_level);
    }

    /* Modifier-shaped mineral seams along the bottom of the newest band. */
    for (int i = 0; i < 4; i++) {
        int x = 6 + i * 14;
        if ((s->mods & MOD_BITS[i]) != 0u) {
            kso_fill_rect(c, x, 64, 9, 3, true);
        } else {
            kso_hline(c, x, 66, 9, true);
        }
    }
}

/* Change clocks shared by both halves. */
static struct {
    uint8_t mods, mods_base;
    uint8_t locks, locks_base;
    uint32_t mods_ms, locks_ms;
    uint8_t primed;
} grp;

static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static void grp_update(const kso_state_t *s) {
    if (grp.primed == 0u) {
        grp.mods = s->mods; grp.mods_base = s->mods;
        grp.locks = s->locks; grp.locks_base = s->locks;
        grp.mods_ms = s->now_ms; grp.locks_ms = s->now_ms;
        grp.primed = 1u;
        return;
    }
    if (grp.mods != s->mods) {
        grp.mods_base = grp.mods;
        grp.mods = s->mods;
        grp.mods_ms = s->now_ms;
    }
    if (grp.locks != s->locks) {
        grp.locks_base = grp.locks;
        grp.locks = s->locks;
        grp.locks_ms = s->now_ms;
    }
}

static int grp_frac(uint8_t now_bits, uint8_t base_bits, uint8_t bit,
                    uint32_t age, int i) {
    bool on = (now_bits & bit) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & bit) == 0u;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * ST_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= ST_POP_MS) return 256;
    return ease_out((int)(t * 256u / ST_POP_MS));
}

/* Lock bits are bright mineral clusters inside a hashed host-rock outline.
 * Newly-set clusters pop on a 100 ms stagger. */
static void draw_inclusions(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 74, "INCLUSIONS", true);
    kso_round_rect(c, 2, 84, 60, 27, 5, true);

    uint32_t total = total_presses(s);
    for (int i = 0; i < 20; i++) {
        uint32_t h = strata_hash((uint32_t)i * 2654435761u + total + 97u);
        int x = 5 + (int)((h >> 24) % 52u);
        int y = 87 + (int)((h >> 16) % 20u);
        kso_px(c, x, y, true);
    }

    uint32_t lage = s->now_ms - grp.locks_ms;
    for (int i = 0; i < 4; i++) {
        int x = 11 + i * 15;
        int y = 92 + (i & 1) * 3;
        kso_line(c, x, y - 3, x + 3, y, true);
        kso_line(c, x + 3, y, x, y + 3, true);
        kso_line(c, x, y + 3, x - 3, y, true);
        kso_line(c, x - 3, y, x, y - 3, true);
        int frac = grp_frac(s->locks, grp.locks_base, LOCK_BITS[i], lage, i);
        if (frac >= 256) {
            kso_fill_circle(c, x, y, 2, true);
            kso_px(c, x + 4, y - 2, true);
            kso_px(c, x - 4, y + 2, true);
        } else if (frac > 0) {
            int r = (2 * frac) / 256;
            if (r < 1) r = 1;
            kso_fill_circle(c, x, y, r, true);
        } else {
            kso_px(c, x, y, true);
        }
        kso_draw_text_centered(c, x, 100, LOCK_NAMES[i], true);
    }
}

static void draw_mod_chips(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t mage = s->now_ms - grp.mods_ms;
    for (int i = 0; i < 4; i++) {
        int x = 2 + i * 15;
        int frac = grp_frac(s->mods, grp.mods_base, MOD_BITS[i], mage, i);
        if (frac <= 0) {
            kso_rect(c, x, 121, 13, 7, true);
            kso_draw_text_centered(c, x + 6, 121, MOD_LETTERS[i], true);
        } else if (frac >= 256) {
            kso_fill_rect(c, x, 121, 13, 7, true);
            kso_draw_text_centered(c, x + 6, 121, MOD_LETTERS[i], false);
        } else {
            kso_rect(c, x, 121, 13, 7, true);
            int w = (13 * frac) / 256;
            int h = (7 * frac) / 256;
            if (w < 1) w = 1;
            if (h < 1) h = 1;
            kso_fill_rect(c, x + (13 - w) / 2, 121 + (7 - h) / 2, w, h, true);
            kso_draw_text_centered(c, x + 6, 121, MOD_LETTERS[i], true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t page = 0u;
    bool have = press_age(s, &page);

    /* Newest band hatch Bayer-fades in over 300 ms after each press. */
    int hatch_level = 16;
    if (have && page < ST_HATCH_MS) hatch_level = (int)(page * 16u / ST_HATCH_MS);

    /* Drill head: pull up 2 px for 100 ms (anticipation), then strike down
     * on an ease-in over 200 ms. */
    int dy = 0;
    if (have && page < ST_ANTIC_MS + ST_STAMP_MS) {
        if (page < ST_ANTIC_MS) {
            dy = -2 * (int)page / (int)ST_ANTIC_MS;
        } else {
            int p = ease_in((int)((page - ST_ANTIC_MS) * 256u / ST_STAMP_MS));
            dy = -2 + (2 * p) / 256;
        }
    }

    kso_draw_text_centered(c, 32, 1, "STRATA", true);
    draw_u32_centered(c, 32, 10, total_presses(s));
    draw_core(c, s, hatch_level);
    draw_drill(c, s, dy);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *layer_name = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    uint32_t page = 0u;
    bool have = press_age(s, &page);
    grp_update(s);

    /* Magnified hatch crossfades on the same 300 ms beat as the core. */
    int hatch_level = 16;
    if (have && page < ST_HATCH_MS) hatch_level = (int)(page * 16u / ST_HATCH_MS);

    /* Fossil key: previous key until 100 ms after the press, then Bayer-
     * fades in over 200 ms (follow-through). */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    char key[8];
    const char *source = kage < ST_DELAY_MS && key_trk.prev[0] != '\0'
                       ? key_trk.prev
                       : (s->last_key[0] != '\0' ? s->last_key : "IDLE");
    int n = 0;
    while (source[n] != '\0' && n < 7) {
        key[n] = source[n];
        n++;
    }
    key[n] = '\0';
    int key_level = 16;
    if (kage >= ST_DELAY_MS && kage < ST_DELAY_MS + ST_FADE_MS) {
        key_level = (int)((kage - ST_DELAY_MS) * 16u / ST_FADE_MS);
    } else if (kage < ST_DELAY_MS && key_trk.prev[0] != '\0') {
        key_level = 16;
    }

    kso_draw_text_centered(c, 32, 1, "MAGNIFIED", true);
    kso_round_rect(c, 2, 10, 60, 13, 3, true);
    kso_draw_marquee_centered(c, 4, 56, 13, layer_name, event_clock(s), true);

    draw_magnified_band(c, s, hatch_level, key, key_level);
    draw_inclusions(c, s);

    kso_draw_text(c, 2, 113, "L", true);
    draw_u32(c, 8, 113, s->left_presses % 10000u);
    kso_draw_text(c, 34, 113, "R", true);
    draw_u32(c, 40, 113, s->right_presses % 10000u);
    draw_mod_chips(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    grp_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
