// Animation: balanced
/*
 * PoC 225 — "Blade Temper" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps idle. All motion is procedural
 * in now_ms plus the state snapshot; no animation state is retained. The
 * press total chooses the latest bright temper mark, so every press advances
 * it along the edge. All artwork is original geometric pixel art inspired by
 * desert blades.
 *
 * Left:  a long, bowed diagonal blade with a cleared fuller, hashed edge
 *        glints, a small angular guard, and the latest temper spark. Low
 *        layer bits and the four modifier bits are cut into the grip as
 *        separate rows of handle notches.
 * Right: a twelve-slot temper ledger beside a small hilt schematic. The
 *        hilt repeats the modifier and layer notches; lock pins, WPM heat
 *        pips, and bounded layer/last-key captions complete the status panel.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 * - Easing family: decelerate. Hero spark travel and all fade-ins use
 *   ease_out; dims/fade-outs (anticipation dip, settle ring, wrap
 *   crossfade-out) use ease_in; the wrap crossfade blend is symmetric
 *   ease_in_out. No linear motion outside the ambient glint loop.
 * - Layers: HERO = the temper spark: 100ms anticipation counter-move, then
 *   a 400ms ease_out travel along the bowed edge with a 2px sine arc, then
 *   a 200ms follow-through settle ring. SUPPORT = the temper ledger: the
 *   five newest cells re-temper in a 100ms-staggered Bayer wave (500ms cap)
 *   and the newest cell's rim fades in 1 frame after the hero lands.
 *   TEXTURE = edge glints twinkling on a slow 3200ms sine at Bayer density.
 * - Timing: every duration is a multiple of 100ms (100/200/400/500/600ms);
 *   the panel holds still from 700ms after a press until the next one.
 * - Anticipation: 1-frame (100ms) counter-move opposite the travel plus a
 *   Bayer dim before the spark moves. Follow-through: settle ring and
 *   ledger rim trail the hero by 1 frame (100ms).
 * - Mode changed events -> balanced so motion can be procedural in now_ms.
 */
#include "oled_canvas.h"

#define BLADE_TIP_Y       23
#define BLADE_BASE_Y      92
#define BLADE_SPAN        (BLADE_BASE_Y - BLADE_TIP_Y)
#define BLADE_BASE_X      16
#define BLADE_TIP_X       52
#define HANDLE_TOP        96
#define HANDLE_BOTTOM     119
#define TEMPER_SLOTS      12u
#define LAYER_NOTCHES     4u
#define HEAT_PIPS         6u

/* Motion timing — all multiples of 100ms (1 frame at 10fps). */
#define BD_ANTIC_MS       100u  /* 1-frame counter-move before the hero moves */
#define BD_TRAVEL_MS      400u  /* hero spark eased travel between slots */
#define BD_SETTLE_MS      200u  /* follow-through ring after the hero lands */
#define BD_STAGGER_MS     100u  /* per-cell ledger stagger (1 frame) */
#define BD_WAVE_CELLS     5u    /* stagger cap: 5 cells x 100ms = 500ms */

/* --- Motion toolkit (see docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer matrix: a pixel is on when BAYER4[(y&3)*4+(x&3)] < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither "opacity" test, level 0..16 (16 = fully on). */
static bool dither_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < (uint8_t)level;
}

static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    kso_px(c, x, y, dither_hit(x, y, level));
}

/* Dithered variant of kso_blit_mask: set bits paint only where the Bayer
 * threshold passes, simulating opacity `level` (0..16) on a 1-bit panel. */
static void blit_mask_dither(kso_canvas_t *c, int x, int y, int w, int h,
                             const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) {
                dither_px(c, x + i, y + j, level);
            }
        }
    }
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return ease_in(t * 2) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Elapsed ms -> fixed-point progress [0,256] over duration_ms. */
static int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

/* Ms since the last press; "no press yet" reads as a very large age. */
static uint32_t press_age_ms(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
}

static const uint8_t MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_LETTERS[4][2] = { "C", "S", "A", "G" };
static const uint8_t LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};
static const char LOCK_LETTERS[4][2] = { "N", "C", "S", "W" };

/* Original 5x5 temper spark, row-major MSB-first 1bpp (high five bits). */
static const uint8_t TEMPER_SPARK[5] = {
    0x20, /* ..#.. */
    0x70, /* .###. */
    0xF8, /* ##### */
    0x70, /* .###. */
    0x20  /* ..#.. */
};

/* Cheap deterministic hash for glints and other fixed pseudo-random placement. */
static uint8_t hash8(uint32_t n) {
    return (uint8_t)((n * 2654435761u + 97u) >> 24);
}

static uint32_t press_total(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Slot zero is the first mark; subsequent presses walk toward the tip. */
static unsigned latest_slot(uint32_t total) {
    return total == 0u ? 0u : (unsigned)((total - 1u) % TEMPER_SLOTS);
}

/* Unsigned decimal into an 11-byte buffer; returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    const char *text = fmt_u32(buf, v);
    kso_draw_text(c, right - kso_text_width(text), y, text, true);
}

/* The centerline is a straight diagonal plus a half-sine bow. */
static int blade_center(int y) {
    if (y <= BLADE_TIP_Y) return BLADE_TIP_X;
    if (y >= BLADE_BASE_Y) return BLADE_BASE_X;
    int from_base = BLADE_BASE_Y - y;
    int phase = from_base * 16 / BLADE_SPAN;
    int linear = BLADE_BASE_X +
                 from_base * (BLADE_TIP_X - BLADE_BASE_X) / BLADE_SPAN;
    return linear + kso_sin32((uint32_t)phase) * 4 / 127;
}

static int blade_half_width(int y) {
    if (y <= BLADE_TIP_Y) return 0;
    if (y >= BLADE_BASE_Y) return 6;
    return 1 + (y - BLADE_TIP_Y) * 5 / BLADE_SPAN;
}

/* Solid silhouette first; the cleared, curved fuller is a second pass. */
static void draw_blade(kso_canvas_t *c) {
    for (int y = BLADE_TIP_Y; y <= BLADE_BASE_Y; y++) {
        int cx = blade_center(y);
        int half = blade_half_width(y);
        kso_hline(c, cx - half, y, half * 2 + 1, true);
    }
    for (int y = BLADE_TIP_Y + 10; y <= BLADE_BASE_Y - 6; y++) {
        int half = blade_half_width(y);
        if (half >= 2) {
            int cx = blade_center(y);
            kso_hline(c, cx - 1, y, 2, false);
            if ((y & 3) == 0) kso_px(c, cx + 2, y, false);
        }
    }
}

/* TEXTURE layer: deterministic glints just outside the cutting edge
 * twinkle on a slow 3200ms sine (100ms-quantized) at Bayer density
 * instead of binary on/off. */
static void draw_edge_glints(kso_canvas_t *c, uint32_t total, uint32_t now_ms) {
    for (unsigned i = 0u; i < 8u; i++) {
        int y = 34 + (int)i * 7;
        int x = blade_center(y) + blade_half_width(y);
        uint8_t h = hash8((uint32_t)i * 37u + total * 11u + 5u);
        if ((h & 3u) == 0u) {
            int level = 8 + (kso_sin32(now_ms / 100u + i * 5u) * 8) / 127;
            dither_px(c, x + 1, y, level);
            if ((h & 4u) != 0u) dither_px(c, x + 2, y - 1, level);
        }
    }
}

static void slot_pos(unsigned slot, int *x, int *y) {
    *y = 82 - (int)slot * 4;
    *x = blade_center(*y) + blade_half_width(*y) + 1;
}

/* Spark artwork at (x,y) with Bayer "opacity" level (0..16). */
static void draw_spark_at(kso_canvas_t *c, int x, int y, int level) {
    kso_fill_rect(c, x - 2, y - 2, 5, 5, false);
    blit_mask_dither(c, x - 2, y - 2, 5, 5, TEMPER_SPARK, level);
    dither_px(c, x + 3, y, level);
    dither_px(c, x, y - 3, level);
}

/* HERO layer: the temper spark. On each press it dips 1px opposite the
 * travel for 100ms (anticipation), rides a 400ms ease_out arc along the
 * bowed edge to the newest slot, then a settle ring trails it for 200ms
 * (follow-through). A slot wrap crossfades with Bayer instead of jumping. */
static void draw_temper_hero(kso_canvas_t *c, const kso_state_t *s,
                             uint32_t total) {
    unsigned slot_new = latest_slot(total);
    int xn, yn;
    slot_pos(slot_new, &xn, &yn);
    uint32_t age = press_age_ms(s);

    if (total == 0u) {
        kso_rect(c, xn - 1, yn - 1, 3, 3, true);
        return;
    }
    if (age >= BD_ANTIC_MS + BD_TRAVEL_MS + BD_SETTLE_MS) {
        draw_spark_at(c, xn, yn, 16);  /* at rest: the static spark */
        return;
    }

    unsigned slot_old = total >= 2u ? (unsigned)((total - 2u) % TEMPER_SLOTS)
                                    : slot_new;
    int xo, yo;
    slot_pos(slot_old, &xo, &yo);

    if (age < BD_ANTIC_MS) {
        /* Anticipation: 1-frame counter-move opposite the travel + dim. */
        int dir = yn <= yo ? 1 : -1;
        int level = 16 - (ease_in(progress256(age, BD_ANTIC_MS)) * 8) / 256;
        draw_spark_at(c, xo, yo + dir, level);
    } else if (age < BD_ANTIC_MS + BD_TRAVEL_MS) {
        uint32_t t = age - BD_ANTIC_MS;
        int p = progress256(t, BD_TRAVEL_MS);
        if (slot_new >= slot_old) {
            /* Eased travel along the bowed edge plus a 2px sine arc. */
            int e = ease_out(p);
            int arc = (kso_sin32((uint32_t)(p / 16)) * 2) / 127;
            int x = xo + (xn - xo) * e / 256 + arc;
            int y = yo + (yn - yo) * e / 256;
            draw_spark_at(c, x, y, 16);
        } else {
            /* Slot wrap: symmetric Bayer crossfade, no full-blade jump. */
            int blend = ease_in_out(p);
            draw_spark_at(c, xo, yo, 16 - (blend * 16) / 256);
            draw_spark_at(c, xn, yn, (blend * 16) / 256);
        }
    } else {
        /* Follow-through: settle ring trails the landed hero by 1 frame. */
        uint32_t t = age - BD_ANTIC_MS - BD_TRAVEL_MS;
        int level = 16 - (ease_in(progress256(t, BD_SETTLE_MS)) * 16) / 256;
        draw_spark_at(c, xn, yn, 16);
        dither_px(c, xn + 3, yn, level);
        dither_px(c, xn - 3, yn, level);
        dither_px(c, xn, yn - 3, level);
        dither_px(c, xn, yn + 3, level);
    }
}

static int handle_x(int y) {
    return BLADE_BASE_X - (y - HANDLE_TOP) * 7 / (HANDLE_BOTTOM - HANDLE_TOP);
}

/* A square socket is dark when off and fully bright when on. */
static void draw_notch(kso_canvas_t *c, int x, int y, bool on) {
    kso_rect(c, x, y, 4, 4, true);
    kso_fill_rect(c, x + 1, y + 1, 2, 2, on);
}

/* The grip carries layer sockets on one rail and modifier sockets on the other. */
static void draw_left_handle(kso_canvas_t *c, const kso_state_t *s) {
    /* Small geometric guard with two swept, angular tabs. */
    kso_line(c, 7, 96, 25, 92, true);
    kso_line(c, 8, 98, 26, 94, true);
    kso_fill_rect(c, 13, 93, 7, 5, true);
    kso_px(c, 6, 95, true);
    kso_px(c, 27, 93, true);

    for (int y = HANDLE_TOP + 1; y <= HANDLE_BOTTOM; y++) {
        int x = handle_x(y);
        kso_hline(c, x - 2, y, 5, true);
    }
    for (int y = 101; y <= 116; y += 5) {
        int x = handle_x(y);
        kso_hline(c, x - 1, y, 3, false);
    }
    kso_hline(c, 6, 120, 9, true);

    for (unsigned i = 0u; i < LAYER_NOTCHES; i++) {
        int y = 98 + (int)i * 6;
        int hx = handle_x(y);
        kso_fill_rect(c, hx - 2, y + 1, 2, 2, false);
        draw_notch(c, hx - 6, y, (s->layer & (1u << i)) != 0u);
    }
    for (unsigned i = 0u; i < 4u; i++) {
        int y = 100 + (int)i * 5;
        int hx = handle_x(y);
        kso_fill_rect(c, hx + 1, y + 1, 2, 2, false);
        draw_notch(c, hx + 3, y, (s->mods & MOD_BITS[i]) != 0u);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    kso_draw_text_centered(c, 32, 2, "BLADE", true);
    kso_draw_text_centered(c, 32, 11, "TEMPER", true);
    kso_hline(c, 4, 20, 56, true);

    draw_blade(c);
    draw_edge_glints(c, total, s->now_ms);
    draw_temper_hero(c, s, total);
    draw_left_handle(c, s);

    kso_draw_text(c, 2, 121, "SAND", true);
    draw_u32_right(c, 62, 121, (uint32_t)latest_slot(total) + 1u);
}

/* Bayer fade-in level for the newest ledger cell's rim: starts 1 frame
 * (100ms) after the hero spark lands, then resolves over 100ms. */
static int rim_level(uint32_t age) {
    uint32_t land = BD_ANTIC_MS + BD_TRAVEL_MS;  /* hero lands at 500ms */
    if (age < land) return 0;
    if (age >= land + BD_STAGGER_MS) return 16;
    return (ease_out(progress256(age - land, BD_STAGGER_MS)) * 16) / 256;
}

/* SUPPORT layer: two columns of six ledger cells. On each press the five
 * newest filled cells re-temper in a 100ms-staggered Bayer wave capped at
 * 500ms; the newest cell's bright rim fades in one frame after the hero
 * lands (follow-through). Older cells and the idle panel stay static. */
static void draw_ledger(kso_canvas_t *c, uint32_t total, uint32_t age) {
    unsigned filled = total >= TEMPER_SLOTS ? TEMPER_SLOTS : (unsigned)total;
    unsigned latest = latest_slot(total);
    kso_rect(c, 2, 24, 34, 50, true);
    kso_draw_text_centered(c, 19, 27, "MARKS", true);
    for (unsigned i = 0u; i < TEMPER_SLOTS; i++) {
        int x = 5 + (int)(i % 2u) * 15;
        int y = 36 + (int)(i / 2u) * 6;
        if (i < filled) {
            int level = 16;
            if (total > 0u && i <= latest && latest - i < BD_WAVE_CELLS) {
                uint32_t done = (latest - i + 1u) * BD_STAGGER_MS;
                if (age < done) {
                    level = (ease_out(progress256(age, done)) * 16) / 256;
                }
            }
            for (int yy = 0; yy < 3; yy++) {
                for (int xx = 0; xx < 5; xx++) {
                    dither_px(c, x + xx, y + yy, level);
                }
            }
        } else {
            kso_rect(c, x, y, 5, 3, true);
        }
        kso_hline(c, x + 7, y + 1, 5, true);
        if (total > 0u && i == latest) {
            int level = rim_level(age);
            for (int xx = -1; xx <= 5; xx++) {
                dither_px(c, x + xx, y - 1, level);
                dither_px(c, x + xx, y + 3, level);
            }
            for (int yy = 0; yy < 3; yy++) {
                dither_px(c, x - 1, y + yy, level);
                dither_px(c, x + 5, y + yy, level);
            }
        }
    }
}

/* A small open hilt: modifier sockets left, layer sockets right. */
static void draw_hilt_schematic(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 51, 26, "HILT", true);
    kso_hline(c, 42, 35, 19, true);
    kso_vline(c, 47, 38, 32, true);
    kso_vline(c, 55, 38, 32, true);
    kso_hline(c, 47, 69, 9, true);
    for (int y = 42; y <= 63; y += 7) kso_hline(c, 49, y, 5, true);
    kso_fill_rect(c, 46, 71, 10, 2, true);

    for (unsigned i = 0u; i < 4u; i++) {
        int y = 39 + (int)i * 7;
        kso_draw_text(c, 37, y, MOD_LETTERS[i], true);
        kso_fill_rect(c, 47, y + 1, 2, 2, false);
        draw_notch(c, 43, y, (s->mods & MOD_BITS[i]) != 0u);
        kso_fill_rect(c, 54, y + 1, 2, 2, false);
        draw_notch(c, 57, y, (s->layer & (1u << i)) != 0u);
    }
}

static void draw_lock_pin(kso_canvas_t *c, int x, int y,
                          const char *label, bool on) {
    if (on) kso_fill_rect(c, x, y, 7, 9, true);
    else kso_rect(c, x, y, 7, 9, true);
    kso_draw_text_centered(c, x + 3, y + 1, label, !on);
    kso_px(c, x + 3, y - 1, true);
}

static void draw_locks(kso_canvas_t *c, uint8_t locks) {
    kso_draw_text(c, 2, 88, "LOCK", true);
    for (unsigned i = 0u; i < 4u; i++) {
        draw_lock_pin(c, 30 + (int)i * 8, 87, LOCK_LETTERS[i],
                      (locks & LOCK_BITS[i]) != 0u);
    }
}

static void draw_wpm_heat(kso_canvas_t *c, uint8_t wpm) {
    char buf[11];
    const char *number = fmt_u32(buf, (uint32_t)wpm);
    unsigned heat = ((uint32_t)wpm * HEAT_PIPS + 127u) / 255u;
    kso_draw_text(c, 2, 100, "WPM", true);
    kso_draw_text(c, 22, 100, number, true);
    for (unsigned i = 0u; i < HEAT_PIPS; i++) {
        int x = 43 + (int)i * 3;
        if (i < heat) kso_fill_rect(c, x, 100, 2, 7, true);
        else kso_rect(c, x, 100, 2, 7, true);
    }
}

/* Copy a prefix and at most ten total characters, marking truncation with >. */
static void make_caption(char *buf, const char *prefix, const char *text) {
    int n = 0;
    int i = 0;
    while (n < 10 && prefix[n] != '\0') {
        buf[n] = prefix[n];
        n++;
    }
    while (i < 32 && n < 10 && text[i] != '\0') {
        buf[n] = text[i];
        n++;
        i++;
    }
    if (n > 0 && i < 32 && text[i] != '\0') buf[n - 1] = '>';
    buf[n] = '\0';
}

static void draw_layer_caption(kso_canvas_t *c, const kso_state_t *s) {
    char prefix[6];
    char buf[11];
    int n = 0;
    prefix[n++] = 'L';
    if (s->layer >= 100u) {
        prefix[n++] = (char)('0' + (s->layer / 100u) % 10u);
        prefix[n++] = (char)('0' + (s->layer / 10u) % 10u);
        prefix[n++] = (char)('0' + s->layer % 10u);
    } else if (s->layer >= 10u) {
        prefix[n++] = (char)('0' + (s->layer / 10u) % 10u);
        prefix[n++] = (char)('0' + s->layer % 10u);
    } else {
        prefix[n++] = (char)('0' + s->layer % 10u);
    }
    prefix[n++] = ':';
    prefix[n] = '\0';
    make_caption(buf, prefix, s->layer_name[0] ? s->layer_name : "BASE");
    kso_draw_text(c, 2, 111, buf, true);
}

static void draw_total(kso_canvas_t *c, uint32_t total) {
    char buf[11];
    const char *number = fmt_u32(buf, total);
    int width = kso_text_width(number);
    /* Very large counters get the whole row rather than colliding with SUM. */
    if (width <= 40) kso_draw_text(c, 2, 77, "SUM", true);
    kso_draw_text(c, 62 - width, 77, number, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t age = press_age_ms(s);
    char key_caption[11];

    kso_draw_text_centered(c, 32, 2, "TEMPER", true);
    kso_draw_text_centered(c, 32, 11, "LEDGER", true);
    kso_hline(c, 2, 20, 60, true);

    draw_ledger(c, total, age);
    draw_hilt_schematic(c, s);
    draw_total(c, total);
    draw_locks(c, s->locks);
    draw_wpm_heat(c, s->wpm);

    draw_layer_caption(c, s);
    make_caption(key_caption, "K:", s->last_key[0] ? s->last_key : "READY");
    kso_draw_text(c, 2, 121, key_caption, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
