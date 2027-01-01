// Animation: balanced
/*
 * PoC 26 — "Stat Sheet" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the sheet performs one-shot eased beats on counter, lock,
 * layer and key changes, then holds still.
 *
 * Left:  total press block, proportional L/R split bar, big last-key chip.
 * Right: WPM digits, per-half counters, lock chips, layer pill.
 *
 * Motion: ease-out family for every transition; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the split bar — on each press its left fill takes a
 *                  100 ms anticipation retract, then eases to the new share
 *                  over 300 ms; the split edge rides the fill.
 *         Support: the total and WPM digits Bayer-crossfade over 200 ms
 *                  (the total starting 100 ms after the bar lands — follow-
 *                  through); the last-key chip fades in 100 ms after the
 *                  press; lock chips pop in on a 100 ms stagger (400 ms
 *                  total) with the fill growing from the centre.
 *         Texture: none — the sheet holds still between presses.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define EDGE_X 3
#define EDGE_W 58

#define KS_BAR_MS     300u
#define KS_TOT_DELAY  400u   /* follow-through: 100 ms after the bar lands */
#define KS_FADE_MS    200u
#define KS_KEY_DELAY  100u
#define KS_STAGGER_MS 100u
#define KS_POP_MS     200u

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

/* Keep absurd counters from overflowing the proportional split math. */
static uint32_t clamp_keys(uint32_t v) {
    return v > 99999u ? 99999u : v;
}

/* Decimal into buf (>= 11 bytes); returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

/* Share label such as "L58%" (buf >= 7 bytes); returns the first character. */
static const char *fmt_pct(char *buf, char lead, uint32_t pct) {
    int i = 6;
    buf[i] = '\0';
    buf[--i] = '%';
    do {
        buf[--i] = (char)('0' + (pct % 10u));
        pct /= 10u;
    } while (pct > 0u && i > 1);
    buf[--i] = lead;
    return buf + i;
}

/* Integer-scaled 5x7 text: every font pixel becomes a scale x scale block.
 * level 0..16 gates every pixel through the Bayer dither for crossfades. */
static void draw_scaled(kso_canvas_t *c, int x, int y, const char *text,
                        int scale, int level) {
    for (int n = 0; text[n]; n++) {
        unsigned char u = (unsigned char)text[n];
        if (u < 32u || u > 126u) u = '?';
        for (int col = 0; col < 5; col++) {
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    for (int sy = 0; sy < scale; sy++) {
                        for (int sx = 0; sx < scale; sx++) {
                            int px = x + n * 6 * scale + col * scale + sx;
                            int py = y + row * scale + sy;
                            if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                        }
                    }
                }
            }
        }
    }
}

static void draw_scaled_centered(kso_canvas_t *c, int cx, int y,
                                 const char *text, int scale, int level) {
    draw_scaled(c, cx - kso_text_width(text) * scale / 2, y, text, scale, level);
}

/* Counter row: label on the left, digits right-aligned to the content edge. */
static void counter_row(kso_canvas_t *c, int y, const char *label, uint32_t v) {
    char buf[11];
    const char *num = fmt_u32(buf, v);
    int tw = kso_text_width(num);
    int scale = tw <= 2 ? 2 : 1;          /* 3+ digits need the room the label uses */
    kso_draw_text(c, EDGE_X, y + (scale == 2 ? 4 : 0), label, true);
    int dx = EDGE_X + EDGE_W - tw * scale;
    if (scale == 2) draw_scaled(c, dx, y, num, 2, 16);
    else kso_draw_text(c, dx, y, num, true);
}

/* Small square chip: frac 0 = outline, 256 = filled tile, partial = the
 * fill grows from the centre on an ease-out (staggered pop-in). */
static void lock_chip(kso_canvas_t *c, int x, const char *label, int frac) {
    if (frac <= 0) {
        kso_round_rect(c, x, 88, 13, 11, 3, true);
        kso_draw_text_centered(c, x + 6, 90, label, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, x, 88, 13, 11, 3, true);
        kso_draw_text_centered(c, x + 6, 90, label, false);
        return;
    }
    kso_round_rect(c, x, 88, 13, 11, 3, true);
    int w = (13 * frac) / 256;
    int h = (11 * frac) / 256;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    kso_fill_rect(c, x + (13 - w) / 2, 88 + (11 - h) / 2, w, h, true);
    kso_draw_text_centered(c, x + 6, 90, label, true);
}

/* Value-change clocks for the crossfading readouts. */
static struct {
    uint32_t cur;
    uint32_t prev;
    uint32_t ms;
    uint8_t primed;
} tot_trk, wpm_trk;

/* Last-key clock for the chip follow-through. */
static struct {
    char cur[33];
    char prev[33];
    uint32_t ms;
    uint8_t primed;
} key_trk;

/* Lock-change clock for the staggered chip pop-ins. */
static struct {
    uint8_t locks;
    uint8_t base;
    uint32_t ms;
    uint8_t primed;
} lock_trk;

static ease_track_t bar_trk;

static void copy_str(char *dst, const char *src) {
    int i = 0;
    while (i < 32 && src[i] != '\0') { dst[i] = src[i]; i++; }
    dst[i] = '\0';
}

static int lock_frac(const kso_state_t *s, int bit, int i) {
    bool on = (s->locks & (uint8_t)(1u << bit)) != 0u;
    if (!on) return 0;
    if (lock_trk.primed == 0u || lock_trk.locks != s->locks) {
        lock_trk.base = lock_trk.primed ? lock_trk.locks : s->locks;
        lock_trk.locks = s->locks;
        lock_trk.ms = s->now_ms;
        lock_trk.primed = 1u;
    }
    bool is_new = (lock_trk.base & (uint8_t)(1u << bit)) == 0u;
    uint32_t age = s->now_ms - lock_trk.ms;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * KS_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= KS_POP_MS) return 256;
    return ease_out((int)(t * 256u / KS_POP_MS));
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t l = clamp_keys(s->left_presses);
    uint32_t r = clamp_keys(s->right_presses);
    uint32_t total = l + r;               /* <= 199998: the share below cannot overflow */

    /* Total readout: holds the previous value until 100 ms after the bar
     * lands, then Bayer-crossfades over 200 ms (follow-through). */
    if (tot_trk.primed == 0u || tot_trk.cur != total) {
        tot_trk.prev = tot_trk.primed ? tot_trk.cur : total;
        tot_trk.cur = total;
        tot_trk.ms = s->now_ms;
        tot_trk.primed = 1u;
    }
    uint32_t tage = s->now_ms - tot_trk.ms;

    kso_draw_text_centered(c, 32, 5, "TOTAL", true);
    char tbuf[11], tbuf2[11];
    if (tage < KS_TOT_DELAY) {
        draw_scaled_centered(c, 32, 14, fmt_u32(tbuf, tot_trk.prev), 2, 16);
    } else if (tage < KS_TOT_DELAY + KS_FADE_MS) {
        int p = ease_out((int)((tage - KS_TOT_DELAY) * 256u / KS_FADE_MS));
        draw_scaled_centered(c, 32, 14, fmt_u32(tbuf, tot_trk.prev), 2,
                             16 - (p * 16) / 256);
        draw_scaled_centered(c, 32, 14, fmt_u32(tbuf2, tot_trk.cur), 2,
                             (p * 16) / 256);
    } else {
        draw_scaled_centered(c, 32, 14, fmt_u32(tbuf, tot_trk.cur), 2, 16);
    }
    kso_hline(c, EDGE_X, 32, EDGE_W, true);

    /* Bar labels: rounded shares, which always fit one row at both ends. */
    if (total > 0u) {
        char lb[8], rb[8];
        uint32_t pl = (l * 100u + total / 2u) / total;
        const char *ls = fmt_pct(lb, 'L', pl);
        const char *rs = fmt_pct(rb, 'R', 100u - pl);
        kso_draw_text(c, EDGE_X, 38, ls, true);
        kso_draw_text(c, EDGE_X + EDGE_W - kso_text_width(rs), 38, rs, true);
    } else {
        kso_draw_text_centered(c, 32, 38, "NO KEYS", true);
    }

    /* Split bar: the left share eases toward its target (hero), with a
     * 100 ms anticipation retract built into the track. */
    kso_rect(c, EDGE_X, 46, EDGE_W, 10, true);
    int inner = EDGE_W - 2;
    if (total > 0u) {
        int wl_target = (int)((l * (uint32_t)inner + total / 2u) / total);
        if (wl_target == 0 && l > 0u) wl_target = 1;
        int wl = ease_track(&bar_trk, wl_target, s->now_ms, KS_BAR_MS);
        if (wl > inner) wl = inner;
        if (wl > 0) kso_fill_rect(c, EDGE_X + 1, 47, wl, 8, true);
        if (wl > 0 && wl < inner) kso_vline(c, EDGE_X + 1 + wl, 46, 10, true);
    }

    /* Last-key chip: the new key Bayer-fades in 100 ms after the press
     * (follow-through); the previous key shows until then. */
    if (key_trk.primed == 0u || strcmp(key_trk.cur, s->last_key) != 0) {
        copy_str(key_trk.prev, key_trk.primed ? key_trk.cur : s->last_key);
        copy_str(key_trk.cur, s->last_key);
        key_trk.ms = s->now_ms;
        key_trk.primed = 1u;
    }
    uint32_t kage = s->now_ms - key_trk.ms;

    kso_round_rect(c, EDGE_X, 60, EDGE_W, 42, 6, true);
    const char *key = kage < KS_KEY_DELAY && key_trk.prev[0] != '\0'
                    ? key_trk.prev
                    : (s->last_key[0] ? s->last_key : "READY");
    int level = 16;
    if (kage >= KS_KEY_DELAY && kage < KS_KEY_DELAY + KS_FADE_MS && key_trk.prev[0] != '\0') {
        level = (int)((kage - KS_KEY_DELAY) * 16u / KS_FADE_MS);
    }
    int kw = kso_text_width(key);
    int scale = 3;
    while (scale > 1 && kw * scale > EDGE_W - 8) scale--;
    int ky = 60 + (42 - 7 * scale) / 2;
    if (scale > 1) draw_scaled_centered(c, 32, ky, key, scale, level);
    else kso_draw_marquee_centered(c, EDGE_X + 3, EDGE_W - 6, ky, key, 0u, true);
    kso_draw_text_centered(c, 32, 110, "LAST KEY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[11], buf2[11];

    /* WPM digits: Bayer-crossfade over 200 ms starting 100 ms after the
     * value changes. */
    if (wpm_trk.primed == 0u || wpm_trk.cur != s->wpm) {
        wpm_trk.prev = wpm_trk.primed ? wpm_trk.cur : s->wpm;
        wpm_trk.cur = s->wpm;
        wpm_trk.ms = s->now_ms;
        wpm_trk.primed = 1u;
    }
    uint32_t wage = s->now_ms - wpm_trk.ms;

    kso_draw_text_centered(c, 32, 4, "WPM", true);
    if (wage < 100u) {
        draw_scaled_centered(c, 32, 16, fmt_u32(buf, wpm_trk.prev), 3, 16);
    } else if (wage < 100u + KS_FADE_MS) {
        int p = ease_out((int)((wage - 100u) * 256u / KS_FADE_MS));
        draw_scaled_centered(c, 32, 16, fmt_u32(buf, wpm_trk.prev), 3,
                             16 - (p * 16) / 256);
        draw_scaled_centered(c, 32, 16, fmt_u32(buf2, wpm_trk.cur), 3,
                             (p * 16) / 256);
    } else {
        draw_scaled_centered(c, 32, 16, fmt_u32(buf, wpm_trk.cur), 3, 16);
    }
    kso_hline(c, EDGE_X, 40, EDGE_W, true);

    counter_row(c, 46, "LEFT", clamp_keys(s->left_presses));
    counter_row(c, 68, "RIGHT", clamp_keys(s->right_presses));

    /* Lock flags: N = num, C = caps, S = scroll, W = caps word. Newly-set
     * chips pop in on a 100 ms stagger (400 ms total). */
    lock_chip(c, EDGE_X, "N", lock_frac(s, 0, 0));
    lock_chip(c, EDGE_X + 15, "C", lock_frac(s, 1, 1));
    lock_chip(c, EDGE_X + 30, "S", lock_frac(s, 2, 2));
    lock_chip(c, EDGE_X + 45, "W", lock_frac(s, 3, 3));

    /* Layer pill. */
    kso_round_rect(c, EDGE_X, 104, EDGE_W, 16, 5, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, EDGE_X + 2, EDGE_W - 4, 108, lname, 0u, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
