// Animation: balanced
/*
 * PoC — "Power & Telemetry" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the board animates value transitions with eased motion and
 * then holds still; redraw pacing belongs to the host. The kso_state_t ABI
 * has no battery or USB fields, so battery level, charging and link state are
 * derived deterministically from now_ms purely to demo the rendering patterns;
 * on real firmware map battery_percentage() / is_usb_connected() here.
 *
 * Left:  big battery gauge (outline + tip + proportional fill), inverted
 *        charging bolt while plugged in, 2x percent readout, CHG/LOW status
 *        line, USB plug vs BLE link icon + HOST dot, WPM bar at the bottom.
 * Right: uptime counter, keypress heat strip (recent presses as columns that
 *        re-roll on every press + fresh-press flash), modifier chips,
 *        lock indicator matrix (C/N/S/W cells), layer-name marquee.
 *
 * Motion: ease-out family for every value transition; the demo power model
 *         itself is data, not motion.
 *         Hero:    the battery fill — each level step takes a 1-frame (100 ms)
 *                  anticipation retract, then eases to the new width over
 *                  300 ms; the charging bolt fades in through a Bayer dither
 *                  ramp on the same beat.
 *         Support: the percent readout dips 1 px on the anticipation frame;
 *                  the status line settles 100 ms after the fill lands and
 *                  Bayer-fades in (follow-through); the WPM bar eases on the
 *                  same curve; modifier chips and lock cells pop in with a
 *                  100 ms stagger each (400 ms total, under the 500 ms cap).
 *         Texture: the heat strip's newest column grows eased over 200 ms and
 *                  leaves a 400 ms Bayer-dithered ghost trail.
 *         Restraint: one hero beat per level step, >= 200 ms hold after each
 *         settle; exactly one hero per frame.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define PWR_STEP_MS    1000u  /* demo level steps once per second */
#define PWR_FILL_MS    300u   /* eased fill after the anticipation frame */
#define PWR_ANTIC_MS   100u
#define PWR_STATUS_MS  500u   /* follow-through: status starts 100 ms after
                                 the fill lands (100 + 300 + 100) */
#define PWR_FADE_MS    200u
#define PWR_STAGGER_MS 100u
#define PWR_POP_MS     200u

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
 * ease-out approach to the target over dur_ms. Retargets start from the
 * currently displayed value so mid-animation changes stay continuous. */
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
    int start = tr->from - dir;              /* anticipation counter-move */
    int shown;
    if (age < PWR_ANTIC_MS) {
        shown = start;
    } else {
        uint32_t t = age - PWR_ANTIC_MS;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

/* Fill fraction 0..256 for staggered group item i, or -1 while its 100 ms
 * stagger slot is still pending. */
static int stagger_frac(uint32_t age, int i) {
    uint32_t start = (uint32_t)i * PWR_STAGGER_MS;
    if (age < start) return -1;
    uint32_t t = age - start;
    if (t >= PWR_POP_MS) return 256;
    return ease_out((int)(t * 256u / PWR_POP_MS));
}

/* Demo power model, deterministic from now_ms (see header note). */
static void power_state(const kso_state_t *s, bool *charging, bool *usb, uint32_t *level) {
    uint32_t t = s->now_ms;
    *charging = ((t / 30000u) & 1u) == 0u;        /* plugged in every other 30 s window */
    *usb = ((t / 45000u) & 1u) == 0u;              /* wired link toggles every 45 s window */
    if (*charging) *level = 15u + (t / PWR_STEP_MS) % 85u;  /* rises 15..99 while charging */
    else *level = 100u - (t / PWR_STEP_MS) % 85u;            /* drains 100..15 on battery */
}

/* Right-aligned decimal, no stdio. */
static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* buf >= 9 bytes: "HH:MM:SS", hours mod 100 (uptime-friendly). */
static void fmt_hms(char *buf, uint32_t now_ms) {
    uint32_t t = now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 100u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);
    buf[0] = (char)('0' + hh / 10u);
    buf[1] = (char)('0' + hh % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + mm / 10u);
    buf[4] = (char)('0' + mm % 10u);
    buf[5] = ':';
    buf[6] = (char)('0' + ss / 10u);
    buf[7] = (char)('0' + ss % 10u);
    buf[8] = '\0';
}

/* 2x-scaled 5x7 text (each font pixel becomes a 2x2 block). */
static void draw_text_2x(kso_canvas_t *c, int x, int y, const char *t) {
    for (; *t; t++, x += 12) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*t - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = g[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

static int text_2x_width(const char *t) {
    size_t n = strlen(t);
    return n == 0 ? 0 : (int)(n * 12u - 2u);
}

/* 8x7 lightning bolt, each set bit drawn as a 2x2 block, pixel-inverted so it
   stays visible on top of both lit and unlit battery fill. level 0..16 gates
   the bolt through a Bayer dither so it can fade in. */
static void draw_bolt_inv(kso_canvas_t *c, int x, int y, int level) {
    static const uint8_t B[7] = {
        0x0C, /* ....##.. */
        0x18, /* ...##... */
        0x3E, /* ..#####. */
        0x18, /* ...##... */
        0x30, /* ..##.... */
        0x60, /* .##..... */
        0xC0  /* ##...... */
    };
    for (int j = 0; j < 7; j++) {
        for (int i = 0; i < 8; i++) {
            if (B[j] & (uint8_t)(0x80u >> i)) {
                for (int dy = 0; dy < 2; dy++) {
                    for (int dx = 0; dx < 2; dx++) {
                        int px = x + i * 2 + dx;
                        int py = y + j * 2 + dy;
                        if (fade_hit(px, py, level)) {
                            kso_px(c, px, py, !kso_get_px(c, px, py));
                        }
                    }
                }
            }
        }
    }
}

/* Small USB-A plug icon. */
static void draw_plug(kso_canvas_t *c, int x, int y) {
    kso_vline(c, x + 2, y, 4, true);      /* prongs */
    kso_vline(c, x + 5, y, 4, true);
    kso_rect(c, x, y + 4, 8, 6, true);    /* body */
    kso_px(c, x + 8, y + 5, true);        /* tip */
    kso_px(c, x + 9, y + 5, true);
    kso_px(c, x + 8, y + 8, true);
    kso_px(c, x + 9, y + 8, true);
}

/* Modifier chip; frac 0 = outline, 256 = full inverted, partial = the fill
 * grows from the centre on an ease-out (staggered pop-in). */
static void mod_chip(kso_canvas_t *c, int x, int y, int frac, const char *label) {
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
    if (w > 0) kso_fill_rect(c, x + (14 - w) / 2, y + 2, w, 6, true);
    kso_draw_text_centered(c, x + 7, y + 2, label, true);
}

/* Lock cell; same frac contract as mod_chip but 14x12. */
static void lock_cell(kso_canvas_t *c, int x, int y, int frac, char label) {
    char l[2] = { label, '\0' };
    if (frac <= 0) {
        kso_round_rect(c, x, y, 14, 12, 3, true);
        kso_draw_text_centered(c, x + 7, y + 3, l, true);
        return;
    }
    if (frac >= 256) {
        kso_fill_round_rect(c, x, y, 14, 12, 3, true);
        kso_draw_text_centered(c, x + 7, y + 3, l, false);
        return;
    }
    kso_round_rect(c, x, y, 14, 12, 3, true);
    int h = (12 * frac) / 256;
    if (h > 0) kso_fill_rect(c, x + 2, y + (12 - h) / 2, 10, h, true);
    kso_draw_text_centered(c, x + 7, y + 3, l, true);
}

/* Group-change clocks for the staggered chip/cell pop-ins. base holds the
 * group value from before the change so only newly-active items animate. */
static struct {
    uint8_t mods, mods_base;
    uint8_t locks, locks_base;
    uint32_t mods_ms, locks_ms;
    uint8_t primed;
} grp;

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

/* frac for group item i: newly-active items pop in on their stagger slot,
 * everything else snaps to its settled state. */
static int grp_frac(uint8_t now_bits, uint8_t base_bits, int bit, uint32_t age, int i) {
    bool on = (now_bits & (uint8_t)(1u << bit)) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & (uint8_t)(1u << bit)) == 0u;
    if (!is_new || age >= 500u) return 256;
    int f = stagger_frac(age, i);
    return f < 0 ? 0 : f;
}

static ease_track_t fill_track;
static ease_track_t wpm_track;

/* Charging-state clock for the bolt's Bayer fade-in. */
static struct {
    uint8_t charging;
    uint32_t ms;
    uint8_t primed;
} chg;

/* Status-line follow-through clock. */
static struct {
    int cur;
    int prev;
    uint32_t ms;
    uint8_t primed;
} st;

static int status_code(bool charging, uint32_t level) {
    if (charging) return 0;
    return level < 20u ? 1 : 2;
}

static const char *status_text(int code) {
    return code == 0 ? "CHARGING" : code == 1 ? "LOW BATT" : "ON BATTERY";
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool charging, usb;
    uint32_t level;
    power_state(s, &charging, &usb, &level);

    kso_draw_text_centered(c, 32, 2, "POWER", true);

    /* battery gauge: outline 46x22 + terminal tip, eased proportional fill */
    kso_rect(c, 6, 14, 46, 22, true);
    kso_fill_rect(c, 52, 20, 4, 10, true);
    int target_fill = (int)((42u * level) / 100u); /* interior x 8..49, y 16..33 */
    int fill_w = ease_track(&fill_track, target_fill, s->now_ms, PWR_FILL_MS);
    if (fill_w > 0) kso_fill_rect(c, 8, 16, fill_w, 18, true);

    /* Charging bolt: 100 ms ghost (anticipation shimmer), then a Bayer
     * fade-in ramp over 200 ms on the same beat as the fill. */
    if (chg.primed == 0u || chg.charging != (uint8_t)charging) {
        chg.charging = (uint8_t)charging;
        chg.ms = s->now_ms;
        chg.primed = 1u;
    }
    if (charging) {
        uint32_t cage = s->now_ms - chg.ms;
        int level_bolt;
        if (cage < 100u) level_bolt = 8;
        else {
            uint32_t t = cage - 100u;
            if (t > 200u) t = 200u;
            level_bolt = 8 + (ease_out((int)(t * 256u / 200u)) * 8) / 256;
        }
        draw_bolt_inv(c, 21, 18, level_bolt);    /* centered 16x14 bolt */
    }

    /* percent readout, 2x scaled; dips 1 px on the anticipation frame */
    char pct[4];
    pct[0] = (char)('0' + (level / 10u) % 10u);
    pct[1] = (char)('0' + level % 10u);
    pct[2] = '%';
    pct[3] = '\0';
    uint32_t fage = s->now_ms - fill_track.ms;
    int pct_dy = (fill_track.primed && fage < PWR_ANTIC_MS) ? 1 : 0;
    draw_text_2x(c, 32 - text_2x_width(pct) / 2, 44 + pct_dy, pct);

    /* Status line: holds the previous state until 100 ms after the fill
     * lands, then Bayer-fades to the new state (follow-through). */
    int code = status_code(charging, level);
    if (st.primed == 0u) {
        st.cur = code; st.prev = code; st.ms = s->now_ms; st.primed = 1u;
    } else if (st.cur != code) {
        st.prev = st.cur; st.cur = code; st.ms = s->now_ms;
    }
    uint32_t sage = s->now_ms - st.ms;
    if (sage < PWR_STATUS_MS) {
        kso_draw_text_centered(c, 32, 64, status_text(st.prev), true);
    } else {
        uint32_t t = sage - PWR_STATUS_MS;
        if (t > PWR_FADE_MS) t = PWR_FADE_MS;
        int p = ease_out((int)(t * 256u / PWR_FADE_MS));
        draw_text_fade_centered(c, 32, 64, status_text(st.cur), (p * 16) / 256);
    }

    kso_hline(c, 4, 78, 56, true);

    /* link row: USB plug icon vs BLE text, HOST dot on the right */
    if (usb) {
        draw_plug(c, 4, 84);
        kso_draw_text(c, 16, 87, "USB", true);
    } else {
        kso_draw_text(c, 4, 87, "BLE", true);
    }
    kso_vline(c, 36, 84, 12, true);
    kso_draw_text(c, 40, 87, "HOST", true);
    if (usb) kso_fill_rect(c, 60, 95, 3, 3, true);  /* link dot below the label */
    else kso_rect(c, 60, 95, 3, 3, true);

    kso_hline(c, 4, 102, 56, true);

    /* WPM bar along the bottom, eased on the same curve as the fill */
    kso_draw_text(c, 2, 110, "WPM", true);
    draw_u32_right(c, 62, 110, s->wpm);
    kso_rect(c, 2, 120, 60, 8, true);
    int wpm = s->wpm > 120u ? 120 : (int)s->wpm;
    int wf = ease_track(&wpm_track, (58 * wpm) / 120, s->now_ms, PWR_FILL_MS);
    if (wf > 0) kso_fill_rect(c, 3, 121, wf, 6, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[9];
    kso_draw_text_centered(c, 32, 2, "TELEMETRY", true);

    /* uptime counter */
    kso_draw_text(c, 2, 12, "UPTIME", true);
    fmt_hms(buf, s->now_ms);
    kso_draw_text(c, 2, 22, buf, true);

    kso_hline(c, 4, 34, 56, true);

    /* keypress heat strip: 15 columns, heights re-roll with every press count.
     * The newest column grows on an ease-out over 200 ms and leaves a
     * Bayer-dithered ghost trail that settles over 400 ms (follow-through). */
    kso_draw_text(c, 2, 38, "HEAT", true);
    uint32_t total = s->left_presses + s->right_presses;
    draw_u32_right(c, 62, 38, total);
    uint32_t mix = total * 2654435761u;
    uint32_t page = s->now_ms - s->last_press_ms;
    bool have_press = s->last_press_ms != 0u && page <= 0x7fffffffu;
    for (int i = 0; i < 15; i++) {
        int h = 2 + (int)((mix >> (unsigned)i) % 23u); /* 2..24 */
        int x = 2 + i * 4;
        if (i == 14 && have_press && page < 400u) {
            if (page < 200u) {
                int p = ease_out((int)(page * 256u / 200u));
                h = 2 + ((h - 2) * p) / 256;
            }
            kso_fill_rect(c, x, 72 - h, 2, h, true);
            int ghost = (int)((400u - page) * 16u / 400u);
            for (int g = 1; g <= 4; g++) {
                for (int dx = 0; dx < 2; dx++) {
                    if (fade_hit(x + dx, 72 - h - g, ghost)) {
                        kso_px(c, x + dx, 72 - h - g, true);
                    }
                }
            }
            continue;
        }
        kso_fill_rect(c, x, 72 - h, 2, h, true);
    }
    kso_hline(c, 2, 72, 60, true);

    /* modifier chips: newly-active chips pop in with a 100 ms stagger */
    grp_update(s);
    uint32_t mage = s->now_ms - grp.mods_ms;
    mod_chip(c, 2, 82, grp_frac(s->mods, grp.mods_base, 0, mage, 0), "CTRL");
    mod_chip(c, 17, 82, grp_frac(s->mods, grp.mods_base, 1, mage, 1), "SHFT");
    mod_chip(c, 32, 82, grp_frac(s->mods, grp.mods_base, 2, mage, 2), "ALT");
    mod_chip(c, 47, 82, grp_frac(s->mods, grp.mods_base, 3, mage, 3), "GUI");

    /* lock indicator matrix: C N S W cells, same stagger rhythm */
    uint32_t lage = s->now_ms - grp.locks_ms;
    lock_cell(c, 2, 98, grp_frac(s->locks, grp.locks_base, 1, lage, 0), 'C');
    lock_cell(c, 18, 98, grp_frac(s->locks, grp.locks_base, 0, lage, 1), 'N');
    lock_cell(c, 34, 98, grp_frac(s->locks, grp.locks_base, 2, lage, 2), 'S');
    lock_cell(c, 50, 98, grp_frac(s->locks, grp.locks_base, 3, lage, 3), 'W');

    kso_hline(c, 4, 116, 56, true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 120, lname, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
