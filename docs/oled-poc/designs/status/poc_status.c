// Animation: balanced
/*
 * PoC 1 — "Status Minimal" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the panel performs one-shot eased beats on presses and
 * status changes, then holds still.
 *
 * Left:  layer pill, layer pips, live modifier dots, last-key chip.
 * Right: big WPM counter, total keypress counter, lock flags.
 *
 * Motion: ease-out family for every entrance; ease-in-out for the pip slide
 *         (a move that stays on screen); no stray linear motion.
 *         Hero:    the layer pips — on each layer change the active pill
 *                  counter-slides 1 px for 100 ms (anticipation), then eases
 *                  to its new slot over 300 ms.
 *         Support: modifier chips pop in from the centre on an ease-out over
 *                  200 ms, staggered 100 ms (400 ms total); the last-key chip
 *                  and KEY echo Bayer-fade in 100 ms after a key change
 *                  (follow-through); the big WPM digits dip 1 px for 100 ms
 *                  then slide up 2 px over 200 ms; lock flags fade in on a
 *                  100 ms stagger.
 *         Texture: none — the panel holds still between beats (restraint:
 *                  this is the minimal design, so motion stays minimal too).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define ST_POP_MS     200u
#define ST_STAGGER_MS 100u
#define ST_SLIDE_MS   300u
#define ST_FADE_MS    200u
#define ST_DELAY_MS   100u
#define ST_WPM_MS     200u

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

/* Symmetric ease-in-out built on the half-sine. Maps [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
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

/* Modifier chip: frac 0 = outline, 256 = filled, partial = fill grows from
 * the centre on an ease-out (staggered pop-in). */
static void mod_dot(kso_canvas_t *c, int x, int y, int frac, const char *label) {
    if (frac <= 0) {
        kso_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, false);
        return;
    }
    kso_round_rect(c, x, y, 14, 10, 3, true);
    int w = (14 * frac) / 256;
    int h = (10 * frac) / 256;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    kso_fill_rect(c, x + (14 - w) / 2, y + (10 - h) / 2, w, h, true);
    kso_draw_text_centered(c, x + 7, y + 2, label, true);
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

static struct {
    uint32_t wpm;
    uint32_t ms;
    uint8_t primed;
} wpm_trk;

/* Active-pip slide track (x position in px). */
static struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} pip;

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    grp_update(s);

    /* Layer pill */
    kso_fill_round_rect(c, 2, 3, 60, 15, 4, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text_centered(c, 32, 7, lname, false);

    /* Layer pips: up to 8, active one is an elongated pill that eases to
     * its new slot (hero): 100 ms counter-slide, then 300 ms ease-in-out. */
    uint8_t base = s->layer >= 8u ? (uint8_t)(s->layer - 7u) : 0u;
    int active_idx = (int)(s->layer - base);
    int pos[8];
    int px = 6;
    for (int i = 0; i < 8; i++) {
        pos[i] = px;
        px += (i == active_idx) ? 13 : 7;
    }
    int target_x = pos[active_idx];
    if (pip.primed == 0u || pip.target != target_x) {
        pip.from = pip.primed ? pip.shown : target_x;
        pip.target = target_x;
        pip.ms = s->now_ms;
        pip.primed = 1u;
    }
    uint32_t page = s->now_ms - pip.ms;
    int dir = (pip.target > pip.from) ? 1 : (pip.target < pip.from ? -1 : 0);
    int start_x = pip.from - dir;          /* anticipation counter-slide */
    int shown_x;
    if (page < ST_DELAY_MS) {
        shown_x = start_x;
    } else {
        uint32_t t = page - ST_DELAY_MS;
        if (t > ST_SLIDE_MS) t = ST_SLIDE_MS;
        int p = ease_in_out((int)(t * 256u / ST_SLIDE_MS));
        shown_x = start_x + (pip.target - start_x) * p / 256;
    }
    pip.shown = shown_x;
    for (int i = 0; i < 8; i++) {
        if (i == active_idx) {
            kso_fill_round_rect(c, shown_x, 24, 10, 4, 2, true);
        } else {
            kso_fill_rect(c, pos[i], 25, 3, 3, true);
        }
    }

    kso_hline(c, 4, 36, 56, true);

    /* Modifiers as labeled chips; newly-active chips pop on a stagger */
    uint32_t mage = s->now_ms - grp.mods_ms;
    mod_dot(c, 2, 42, grp_frac(s->mods, grp.mods_base, KSO_MOD_CTRL, mage, 0), "CTRL");
    mod_dot(c, 17, 42, grp_frac(s->mods, grp.mods_base, KSO_MOD_SHIFT, mage, 1), "SHFT");
    mod_dot(c, 32, 42, grp_frac(s->mods, grp.mods_base, KSO_MOD_ALT, mage, 2), "ALT");
    mod_dot(c, 47, 42, grp_frac(s->mods, grp.mods_base, KSO_MOD_GUI, mage, 3), "GUI");

    /* Last key chip: Bayer-fades in 100 ms after a key change (follow-
     * through); the previous key shows until then. */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    kso_rect(c, 2, 60, 60, 18, true);
    const char *key = s->last_key[0] ? s->last_key : "READY";
    if (kage < ST_DELAY_MS && key_trk.prev[0] != '\0') {
        kso_draw_text_centered(c, 32, 65, key_trk.prev, true);
    } else if (kage < ST_DELAY_MS + ST_FADE_MS) {
        int p = ease_out((int)((kage - ST_DELAY_MS) * 256u / ST_FADE_MS));
        draw_text_fade_centered(c, 32, 65, key, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 65, key, true);
    }

    /* Lock flags along the bottom: newly-set flags Bayer-fade in on a
     * 100 ms stagger (300 ms total). */
    uint32_t lage = s->now_ms - grp.locks_ms;
    int x = 2;
    struct { uint8_t bit; const char *name; int adv; } flags[3] = {
        { KSO_LOCK_CAPS, "CAPS", 26 },
        { KSO_LOCK_NUM, "NUM", 22 },
        { KSO_LOCK_SCROLL, "SCR", 0 },
    };
    bool any = false;
    for (int i = 0; i < 3; i++) {
        if ((s->locks & flags[i].bit) == 0u) continue;
        any = true;
        bool is_new = (grp.locks_base & flags[i].bit) == 0u;
        if (is_new && lage < 500u) {
            uint32_t start = (uint32_t)i * ST_STAGGER_MS;
            if (lage >= start) {
                uint32_t t = lage - start;
                if (t > ST_FADE_MS) t = ST_FADE_MS;
                int p = ease_out((int)(t * 256u / ST_FADE_MS));
                draw_text_fade(c, x, 118, flags[i].name, (p * 16) / 256);
            }
        } else {
            kso_draw_text(c, x, 118, flags[i].name, true);
        }
        x += flags[i].adv;
    }
    if (!any) {
        kso_draw_text_centered(c, 32, 118, "NO LOCKS", true);
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 4, "WPM", true);

    /* Big WPM digits at 3x: 100 ms dip (anticipation), then slide up 2 px
     * into place over 200 ms on each change. */
    if (wpm_trk.primed == 0u || wpm_trk.wpm != s->wpm) {
        wpm_trk.wpm = s->wpm;
        wpm_trk.ms = s->now_ms;
        wpm_trk.primed = 1u;
    }
    uint32_t wage = s->now_ms - wpm_trk.ms;
    int dy = 0;
    if (wage < ST_DELAY_MS) dy = 1;
    else if (wage < ST_DELAY_MS + ST_WPM_MS) {
        int p = ease_out((int)((wage - ST_DELAY_MS) * 256u / ST_WPM_MS));
        dy = ((256 - p) * 2) / 256;
    }
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, 32 - w / 2 + (int)(p - n) * 18 + col * 3,
                                  16 + dy + row * 3, 3, 3, true);
                }
            }
        }
    }

    kso_hline(c, 4, 42, 56, true);

    /* Total keypresses, split by half */
    kso_draw_text(c, 2, 50, "KEYS", true);
    draw_u32(c, 38, 50, s->left_presses + s->right_presses);

    kso_draw_text(c, 2, 64, "L", true);
    draw_u32(c, 12, 64, s->left_presses);
    kso_draw_text(c, 36, 64, "R", true);
    draw_u32(c, 46, 64, s->right_presses);

    kso_hline(c, 4, 78, 56, true);

    /* Layer + last key echo; the KEY echo follows through 100 ms after a
     * key change with a Bayer fade. */
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_text(c, 2, 86, "LYR", true);
    kso_draw_text(c, 26, 86, lname, true);
    kso_draw_text(c, 2, 98, "KEY", true);
    uint32_t kage = key_trk.primed ? s->now_ms - key_trk.ms : 1000u;
    const char *key = s->last_key[0] ? s->last_key : "-";
    if (kage < ST_DELAY_MS && key_trk.prev[0] != '\0') {
        kso_draw_text(c, 26, 98, key_trk.prev, true);
    } else if (kage < ST_DELAY_MS + ST_FADE_MS) {
        int p = ease_out((int)((kage - ST_DELAY_MS) * 256u / ST_FADE_MS));
        draw_text_fade(c, 26, 98, key, (p * 16) / 256);
    } else {
        kso_draw_text(c, 26, 98, key, true);
    }

    /* Locks */
    kso_draw_text(c, 2, 116, (s->locks & KSO_LOCK_CAPS) ? "[CAPS]" : "", true);
    kso_draw_text(c, 38, 116, (s->locks & KSO_LOCK_NUM) ? "[NUM]" : "", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    grp_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
