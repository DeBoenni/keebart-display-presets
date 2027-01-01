// Animation: balanced
/*
 * PoC 29 — "Modifier Matrix" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the matrix performs one-shot eased beats on modifier, lock
 * and count changes, then holds still.
 *
 * Left:  2x2 matrix of CTRL / SHFT / ALT / GUI cells, a cell filled while
 *        its bit is held (live or oneshot), a chip with the combined
 *        "CTRL+SHFT" style token, and a row of four bit squares.
 * Right: lock list (NUM, CAPS, SCR, CW) as checkbox rows, an oneshot hint
 *        with armed/idle state, and the held-modifier count.
 *
 * Motion: ease-out family for every entrance; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the mod cells — a newly-held cell's fill grows from the
 *                  centre on an ease-out over 200 ms, staggered 100 ms per
 *                  cell (400 ms total, under the 500 ms cap); the bit
 *                  squares pop on the same rhythm.
 *         Support: lock checkboxes wipe left-to-right on the same stagger;
 *                  the combo token Bayer-crossfades over 200 ms starting
 *                  100 ms after the change (follow-through); the OS
 *                  ARMED/IDLE caption switches 100 ms after the change with
 *                  a Bayer fade; the HELD count dips 1 px for 100 ms
 *                  (anticipation) before updating.
 *         Texture: none — the matrix holds still between changes.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define MM_POP_MS     200u
#define MM_STAGGER_MS 100u
#define MM_FADE_MS    200u
#define MM_DELAY_MS   100u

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

static const uint8_t MOD_BIT[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_NAME[4][5] = { "CTRL", "SHFT", "ALT", "GUI" };
static const char MOD_LET[4][2] = { "C", "S", "A", "G" };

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

static int mod_count(uint8_t mods) {
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (mods & MOD_BIT[i]) n++;
    }
    return n;
}

/* Combined held-modifier token, truncated to 9 chars (buf >= 12 bytes). */
static void combo_text(uint8_t mods, char *buf) {
    int i = 0;
    for (int k = 0; k < 4; k++) {
        if (mods & MOD_BIT[k]) {
            if (i > 0 && i < 9) buf[i++] = '+';
            for (int j = 0; MOD_NAME[k][j] && i < 9; j++) buf[i++] = MOD_NAME[k][j];
        }
    }
    if (i == 0) {
        buf[i++] = 'N'; buf[i++] = 'O'; buf[i++] = 'N'; buf[i++] = 'E';
    }
    buf[i] = '\0';
}

/* Change clocks shared by both halves. */
static struct {
    uint8_t mods, mods_base;
    uint8_t locks, locks_base;
    uint32_t mods_ms, locks_ms;
    uint8_t primed;
} grp;

static struct {
    uint8_t mods;
    char cur[12];
    char prev[12];
    uint32_t ms;
    uint8_t primed;
} tok;

static struct {
    int cur;
    int prev;
    uint32_t ms;
    uint8_t primed;
} cnt;

static void copy_str(char *dst, const char *src, int cap) {
    int i = 0;
    while (i < cap - 1 && src[i] != '\0') { dst[i] = src[i]; i++; }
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

/* frac for group item i: newly-active items pop in on their 100 ms stagger
 * slot over 200 ms; everything else snaps to its settled state. */
static int grp_frac(uint8_t now_bits, uint8_t base_bits, uint8_t bit,
                    uint32_t age, int i) {
    bool on = (now_bits & bit) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & bit) == 0u;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * MM_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= MM_POP_MS) return 256;
    return ease_out((int)(t * 256u / MM_POP_MS));
}

/* One matrix cell: frac 0 = outline, 256 = filled + black label, partial =
 * the fill grows from the centre on an ease-out. */
static void mod_cell(kso_canvas_t *c, int x, int y, int frac, const char *label) {
    if (frac <= 0) {
        kso_round_rect(c, x, y, 27, 24, 4, true);
        kso_draw_text_centered(c, x + 13, y + 9, label, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, x, y, 27, 24, 4, true);
        kso_draw_text_centered(c, x + 13, y + 9, label, false);
        return;
    }
    kso_round_rect(c, x, y, 27, 24, 4, true);
    int w = (27 * frac) / 256;
    int h = (24 * frac) / 256;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    kso_fill_rect(c, x + (27 - w) / 2, y + (24 - h) / 2, w, h, true);
    kso_draw_text_centered(c, x + 13, y + 9, label, true);
}

/* Lock checkbox row: square box filled when on, label at the left.
 * frac 0..256 wipes the fill left-to-right on an ease-out. */
static void lock_row(kso_canvas_t *c, int y, int frac, const char *label) {
    kso_rect(c, 2, y, 60, 10, true);
    if (frac <= 0) {
        kso_rect(c, 5, y + 1, 8, 8, true);
    } else if (frac >= 256) {
        kso_fill_rect(c, 5, y + 1, 8, 8, true);
    } else {
        kso_rect(c, 5, y + 1, 8, 8, true);
        kso_fill_rect(c, 5, y + 1, (8 * frac) / 256, 8, true);
    }
    kso_draw_text(c, 18, y + 2, label, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    grp_update(s);
    uint32_t mage = s->now_ms - grp.mods_ms;

    kso_draw_text_centered(c, 32, 2, "MODS", true);

    mod_cell(c, 2, 14, grp_frac(s->mods, grp.mods_base, KSO_MOD_CTRL, mage, 0), "CTRL");
    mod_cell(c, 35, 14, grp_frac(s->mods, grp.mods_base, KSO_MOD_SHIFT, mage, 1), "SHFT");
    mod_cell(c, 2, 44, grp_frac(s->mods, grp.mods_base, KSO_MOD_ALT, mage, 2), "ALT");
    mod_cell(c, 35, 44, grp_frac(s->mods, grp.mods_base, KSO_MOD_GUI, mage, 3), "GUI");

    /* live combination token: Bayer-crossfades over 200 ms starting 100 ms
     * after the mods change (follow-through); the previous token shows
     * until then. */
    char cb[12];
    combo_text(s->mods, cb);
    if (tok.primed == 0u || tok.mods != s->mods) {
        copy_str(tok.prev, tok.primed ? tok.cur : cb, 12);
        copy_str(tok.cur, cb, 12);
        tok.mods = s->mods;
        tok.ms = s->now_ms;
        tok.primed = 1u;
    }
    uint32_t tage = s->now_ms - tok.ms;
    kso_rect(c, 2, 78, 60, 16, true);
    if (tage < MM_DELAY_MS) {
        kso_draw_text_centered(c, 32, 83, tok.prev, true);
    } else if (tage < MM_DELAY_MS + MM_FADE_MS) {
        int p = ease_out((int)((tage - MM_DELAY_MS) * 256u / MM_FADE_MS));
        draw_text_fade_centered(c, 32, 83, tok.cur, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 83, tok.cur, true);
    }

    /* raw bits as labelled squares; newly-set bits pop on the stagger */
    for (int i = 0; i < 4; i++) {
        int x = 4 + i * 16;
        int frac = grp_frac(s->mods, grp.mods_base, MOD_BIT[i], mage, i);
        if (frac <= 0) {
            kso_rect(c, x, 102, 8, 8, true);
        } else if (frac >= 256) {
            kso_fill_rect(c, x, 102, 8, 8, true);
        } else {
            kso_rect(c, x, 102, 8, 8, true);
            int w = (8 * frac) / 256;
            int h = (8 * frac) / 256;
            if (w < 1) w = 1;
            if (h < 1) h = 1;
            kso_fill_rect(c, x + (8 - w) / 2, 102 + (8 - h) / 2, w, h, true);
        }
        kso_draw_text_centered(c, x + 4, 112, MOD_LET[i], true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t lage = grp.primed ? s->now_ms - grp.locks_ms : 1000u;
    uint32_t mage = grp.primed ? s->now_ms - grp.mods_ms : 1000u;

    kso_draw_text_centered(c, 32, 2, "LOCKS", true);
    lock_row(c, 12, grp_frac(s->locks, grp.locks_base, KSO_LOCK_NUM, lage, 0), "NUM");
    lock_row(c, 26, grp_frac(s->locks, grp.locks_base, KSO_LOCK_CAPS, lage, 1), "CAPS");
    lock_row(c, 40, grp_frac(s->locks, grp.locks_base, KSO_LOCK_SCROLL, lage, 2), "SCR");
    lock_row(c, 54, grp_frac(s->locks, grp.locks_base, KSO_LOCK_CAPS_WORD, lage, 3), "CW");

    kso_hline(c, 2, 70, 60, true);

    /* oneshot hint: oneshot modifiers apply to the next key only.
     * Follow-through: the caption switches 100 ms after the mods change,
     * Bayer-fading over 200 ms. */
    kso_draw_text(c, 2, 78, "ONESHOT", true);
    kso_draw_text(c, 2, 90, "1 KEY ONLY", true);
    bool armed = s->mods != 0u;
    const char *caption = armed ? "OS ARMED" : "OS IDLE";
    if (mage < MM_DELAY_MS) {
        kso_draw_text_centered(c, 32, 102, armed ? "OS IDLE" : "OS ARMED", true);
    } else if (mage < MM_DELAY_MS + MM_FADE_MS) {
        int p = ease_out((int)((mage - MM_DELAY_MS) * 256u / MM_FADE_MS));
        draw_text_fade_centered(c, 32, 102, caption, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 102, caption, true);
    }

    kso_hline(c, 2, 112, 60, true);
    /* HELD count: dips 1 px for 100 ms (anticipation) before updating. */
    int held = mod_count(s->mods);
    if (cnt.primed == 0u || cnt.cur != held) {
        cnt.prev = cnt.primed ? cnt.cur : held;
        cnt.cur = held;
        cnt.ms = s->now_ms;
        cnt.primed = 1u;
    }
    uint32_t cage = s->now_ms - cnt.ms;
    kso_draw_text(c, 2, 118 + (cage < MM_DELAY_MS ? 1 : 0), "HELD", true);
    char d[4];
    int n = u32_into(d, (uint32_t)(cage < MM_DELAY_MS ? cnt.prev : cnt.cur));
    d[n] = '\0';
    kso_draw_text(c, 32, 118 + (cage < MM_DELAY_MS ? 1 : 0), d, true);
    kso_draw_text(c, 40, 118, "/4", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    grp_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
