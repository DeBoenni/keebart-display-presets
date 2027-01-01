// Animation: balanced
/*
 * PoC 312 — "Mod Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the grid performs one-shot eased beats on modifier, lock,
 * WPM and key changes, then holds still.
 *
 * Left:  a 2x2 grid of CTRL/SHFT/ALT/GUI tiles, filled while that modifier is
 *        held, the HELD count at 2x, and the held set as one token. Three or
 *        four held modifiers collapse to "<n> MODS", because the four names
 *        spelled out are 17 characters and will not fit in 58 px.
 * Right: NUM/CAPS/SCROLL/WORD rows with a filled ON chip against a plain OFF,
 *        a WPM line with its bar, and the last-key chip.
 *
 * Motion: ease-out family for every entrance; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the modifier tiles — a newly-held tile's fill grows from
 *                  the centre on an ease-out over 200 ms, staggered 100 ms
 *                  per tile (400 ms total, under the 500 ms cap).
 *         Support: the HELD count dips 1 px for 100 ms (anticipation) before
 *                  updating; the held-token plate Bayer-refreshes over
 *                  200 ms starting 100 ms after the change (follow-through);
 *                  lock ON chips pop on the same stagger rhythm; the WPM bar
 *                  eases over 300 ms; the last-key chip fades in 100 ms
 *                  after a key change.
 *         Texture: none — the grid holds still between changes.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define TILE_W 28
#define TILE_H 20

#define MG_POP_MS     200u
#define MG_STAGGER_MS 100u
#define MG_DIP_MS     100u
#define MG_FADE_MS    200u
#define MG_BAR_MS     300u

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

/* Generic eased value track: 100 ms anticipation counter-move, then an
 * ease-out approach to the target over dur_ms. */
typedef struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} ease_track_t;

static int ease_track(ease_track_t *tr, int target, uint32_t now_ms, uint32_t dur_ms) {
    if (tr->primed == 0u || tr->target != target) {
        tr->from = tr->primed ? tr->shown : target;
        tr->target = target;
        tr->ms = now_ms;
        tr->primed = 1u;
    }
    uint32_t age = now_ms - tr->ms;
    int dir = (target > tr->from) ? 1 : (target < tr->from ? -1 : 0);
    int start = tr->from - dir;
    int shown;
    if (age < 100u) {
        shown = start;
    } else {
        uint32_t t = age - 100u;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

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

/* Group-change clocks for the staggered pop-ins (mods, locks) and the
 * follow-through fades (token, key). */
static struct {
    uint8_t mods, mods_base;
    uint8_t locks, locks_base;
    uint32_t mods_ms, locks_ms;
    uint8_t primed;
} grp;

static struct {
    uint8_t mods;
    char token[12];
    char prev_token[12];
    uint32_t ms;
    uint8_t primed;
} tok;

static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

static struct {
    int cur;
    int prev;
    uint32_t ms;
    uint8_t primed;
} cnt;

static ease_track_t bar_trk;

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
    uint32_t start = (uint32_t)i * MG_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= MG_POP_MS) return 256;
    return ease_out((int)(t * 256u / MG_POP_MS));
}

/* One mod tile: frac 0 = outline, 256 = filled, partial = fill grows from
 * the centre on an ease-out. */
static void mod_tile(kso_canvas_t *c, int x, int y, int frac, const char *label) {
    if (frac <= 0) {
        kso_round_rect(c, x, y, TILE_W, TILE_H, 4, true);
        kso_draw_text_centered(c, x + TILE_W / 2, y + 7, label, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, x, y, TILE_W, TILE_H, 4, true);
        kso_draw_text_centered(c, x + TILE_W / 2, y + 7, label, false);
        return;
    }
    kso_round_rect(c, x, y, TILE_W, TILE_H, 4, true);
    int w = (TILE_W * frac) / 256;
    int h = (TILE_H * frac) / 256;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    kso_fill_rect(c, x + (TILE_W - w) / 2, y + (TILE_H - h) / 2, w, h, true);
    kso_draw_text_centered(c, x + TILE_W / 2, y + 7, label, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    char token[12];
    grp_update(s);

    kso_draw_text_centered(c, 32, 2, "MODS", true);

    /* four tiles: newly-held tiles pop in on a 100 ms stagger (hero) */
    uint32_t mage = s->now_ms - grp.mods_ms;
    for (int i = 0; i < 4; i++) {
        int x = 3 + (i & 1) * 30;
        int y = 12 + (i >> 1) * 24;
        int frac = grp_frac(s->mods, grp.mods_base, MOD_BIT[i], mage, i);
        mod_tile(c, x, y, frac, MOD_NAME[i]);
    }

    /* HELD count: dips 1 px for 100 ms (anticipation) before updating. */
    int held = held_count(s->mods);
    if (cnt.primed == 0u || cnt.cur != held) {
        cnt.prev = cnt.primed ? cnt.cur : held;
        cnt.cur = held;
        cnt.ms = s->now_ms;
        cnt.primed = 1u;
    }
    uint32_t cage = s->now_ms - cnt.ms;
    kso_draw_text_centered(c, 32, 62, "HELD", true);
    draw_num(c, 32, 72 + (cage < MG_DIP_MS ? 1 : 0),
             cage < MG_DIP_MS ? cnt.prev : cnt.cur, 2);

    /* Held-token plate: Bayer-refreshes over 200 ms starting 100 ms after
     * the mods change (follow-through); the previous token shows until then. */
    held_token(token, (int)sizeof token, s->mods);
    if (tok.primed == 0u || tok.mods != s->mods) {
        copy_str(tok.prev_token, tok.primed ? tok.token : token, 12);
        copy_str(tok.token, token, 12);
        tok.mods = s->mods;
        tok.ms = s->now_ms;
        tok.primed = 1u;
    }
    uint32_t tage = s->now_ms - tok.ms;
    int plate_level = 16;
    const char *show = tok.token;
    if (tage < MG_DIP_MS) {
        show = tok.prev_token;
    } else if (tage < MG_DIP_MS + MG_FADE_MS) {
        plate_level = (int)((tage - MG_DIP_MS) * 16u / MG_FADE_MS);
    }
    for (int j = 0; j < 20; j++) {
        for (int i = 0; i < 62; i++) {
            if (fade_hit(1 + i, 96 + j, plate_level)) kso_px(c, 1 + i, 96 + j, true);
        }
    }
    kso_draw_text_centered(c, 32, 102, show, plate_level < 8);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LOCKS", true);

    /* a filled ON chip against a plain OFF word; newly-set chips pop in on
     * the same 100 ms stagger as the mod tiles */
    uint32_t lage = s->now_ms - grp.locks_ms;
    for (int i = 0; i < 4; i++) {
        int y = 14 + i * 14;
        kso_draw_text(c, 2, y, LOCK_NAME[i], true);
        int frac = grp_frac(s->locks, grp.locks_base, LOCK_BIT[i], lage, i);
        if (frac <= 0) {
            kso_draw_text(c, 45, y, "OFF", true);
        } else if (frac >= 256) {
            kso_fill_round_rect(c, 43, y - 2, 19, 11, 3, true);
            kso_draw_text_centered(c, 52, y, "ON", false);
        } else {
            kso_round_rect(c, 43, y - 2, 19, 11, 3, true);
            int w = (19 * frac) / 256;
            int h = (11 * frac) / 256;
            if (w < 1) w = 1;
            if (h < 1) h = 1;
            kso_fill_rect(c, 43 + (19 - w) / 2, y - 2 + (11 - h) / 2, w, h, true);
            kso_draw_text_centered(c, 52, y, "ON", true);
        }
    }

    /* WPM line: digits at 2x with the speed bar easing toward its target */
    kso_draw_text(c, 2, 76, "WPM", true);
    draw_num(c, 50, 72, (int)s->wpm, 2);
    int wb_target = (int)s->wpm / 2;
    if (wb_target > 56) wb_target = 56;
    int wb = ease_track(&bar_trk, wb_target, s->now_ms, MG_BAR_MS);
    if (wb > 56) wb = 56;
    kso_rect(c, 2, 90, 60, 7, true);
    if (wb > 0) kso_fill_rect(c, 4, 92, wb, 3, true);

    /* last-key chip: fades in 100 ms after a key change (follow-through) */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key, 33);
        copy_str(key_trk.cur, s->last_key, 33);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;
    kso_draw_text(c, 2, 102, "LAST", true);
    kso_round_rect(c, 2, 111, 60, 15, 4, true);
    char key[12];
    const char *src = (kage < MG_DIP_MS && key_trk.prev[0] != '\0')
                    ? key_trk.prev
                    : (s->last_key[0] != '\0' ? s->last_key : "----");
    fit_copy(key, (int)sizeof key, src, 52);
    if (kage >= MG_DIP_MS && kage < MG_DIP_MS + MG_FADE_MS) {
        int p = ease_out((int)((kage - MG_DIP_MS) * 256u / MG_FADE_MS));
        draw_text_fade_centered(c, 32, 115, key, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 115, key, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
