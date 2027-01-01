// Animation: balanced
/*
 * PoC 225 — "Maker Hook Rite" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, 2 fps after 10 s idle, sleep after 60 s.
 * An original geometric maker hook performs over a dry ritual basin. A fresh
 * press starts a short descent, WPM sets its reach, and 1.8 s without a press
 * begins a 1.8 s retraction. Every frame derives from the state snapshot; no
 * persistent or writable static state is kept.
 *
 * Left:  a thick curved hook hangs from a line over a broken elliptical basin.
 *        Its dithered shadow widens as it descends toward three tiny sandtrout
 *        curves. Dry cracks, a WPM readout, and a four-cell reach gauge complete
 *        the surface view.
 * Right: a subsurface cutaway with six sandtrout gathered around one water
 *        droplet and dashed ripples. Hook-shadow bands widen above them. Layer,
 *        layer-name and modifier ritual tabs sit below, with a clipped marquee
 *        caption for the last key.
 *
 * Motion: ease-out family. HERO: the hook strike — a 100 ms anticipation
 * (the hook counter-moves up 2 px), a 400 ms ease-out descent that settles
 * at full reach, a hold, then an 1800 ms ease-in retraction that
 * accelerates away. SUPPORT: the shadow widens with descent through a 4x4
 * Bayer dither (soft penumbra instead of a checkerboard); the sandtrout
 * scatter on a 100 ms follow-through lag, settling one frame after the hero
 * stops. STAGGER: a startle wave radiates from the struck droplet — pairs
 * of sandtrout jump outward every 100 ms (300 ms total, under the 500 ms
 * cap), each jump easing out and back over 200 ms. TEXTURE: strata lines
 * and ripple rings drift on slow quantized sines; the basin holds as the
 * anchor. All durations are multiples of 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define DH_ACTIVE_MS 1800u
#define DH_RETRACT_MS 1800u
#define DH_ATTACK_MS 400u
#define DH_ANTICIPATION_MS 100u
#define DH_REST_DESCENT 4

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer ordered-dither matrix; pixel painted if threshold < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither pixel: level 0..16 simulates opacity on the 1-bit panel. */
static inline void dither_px(kso_canvas_t *c, int x, int y, int level, bool on) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, on);
}

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: gentle start, fast end (exits). */
static inline int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */

/* Elapsed time as 0..256 progress over a 100 ms-quantized duration. */
static inline int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0u || elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

/* All derived motion has one owner so both views agree on the hook position. */
typedef struct {
    int descent;
    int energy;
    bool active;
} dh_motion_t;

/* Original 7x9 water droplet and 7-point sandtrout curve, MSB-first/local. */
static const uint8_t DH_DROPLET[9] = {
    0x10, /* ...#... */
    0x38, /* ..###.. */
    0x38, /* ..###.. */
    0x7C, /* .#####. */
    0x7C, /* .#####. */
    0xFE, /* ####### */
    0xFE, /* ####### */
    0x7C, /* .#####. */
    0x38  /* ..###.. */
};

static const int8_t DH_TROUT_LX[7] = {-3, -2, -1, 0, 1, 2, 3};
static const int8_t DH_TROUT_LY[7] = {1, 0, -1, -1, -1, 0, 1};

static uint32_t dh_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static dh_motion_t dh_motion_of(const kso_state_t *s) {
    dh_motion_t m;
    uint32_t age = s->now_ms - s->last_press_ms;
    int energy = (int)(s->wpm / 12u);
    int reach;
    int descent = DH_REST_DESCENT;

    if (energy > 6) energy = 6;
    reach = 28 + energy * 3;
    m.active = s->last_press_ms != 0u && age < DH_ACTIVE_MS;

    /* Unsigned age deliberately handles the now_ms/last_press_ms wrap case. */
    if (s->last_press_ms != 0u) {
        if (age < DH_ANTICIPATION_MS) {
            /* Anticipation: 1-frame counter-move — the hook rises 2 px
             * before it strikes. */
            descent = DH_REST_DESCENT - 2;
        } else if (age < DH_ANTICIPATION_MS + DH_ATTACK_MS) {
            /* Ease-out strike: fast start, gentle settle at full reach. */
            int t = ease_out(progress256(age - DH_ANTICIPATION_MS,
                                         DH_ATTACK_MS));
            descent = (DH_REST_DESCENT - 2) +
                      (reach - (DH_REST_DESCENT - 2)) * t / 256;
        } else if (age < DH_ACTIVE_MS) {
            descent = reach;
        } else if (age < DH_ACTIVE_MS + DH_RETRACT_MS) {
            /* Ease-in retraction: accelerates away back to rest. */
            uint32_t left = DH_ACTIVE_MS + DH_RETRACT_MS - age;
            int t = ease_in(progress256(DH_RETRACT_MS - left, DH_RETRACT_MS));
            descent = reach - (reach - DH_REST_DESCENT) * t / 256;
        }
    }

    m.descent = descent;
    m.energy = energy;
    return m;
}

/* Integer ellipse point; phase + 8 is cosine on the 32-step sine table. */
static void dh_ellipse_point(int cx, int cy, int rx, int ry, uint32_t phase,
                             int *x, int *y) {
    *x = cx + kso_sin32(phase + 8u) * rx / 127;
    *y = cy + kso_sin32(phase) * ry / 127;
}

static bool dh_basin_gap(uint32_t phase) {
    phase &= 31u;
    return (phase >= 3u && phase <= 5u) ||
           (phase >= 14u && phase <= 15u) ||
           (phase >= 25u && phase <= 26u);
}

/* Two broken elliptical arcs and radial joints form the dry ritual basin. */
static void dh_basin(kso_canvas_t *c) {
    for (uint32_t phase = 0u; phase < 32u; phase++) {
        int ox0, oy0, ox1, oy1;
        int ix0, iy0, ix1, iy1;

        if (dh_basin_gap(phase) || dh_basin_gap(phase + 1u)) continue;
        dh_ellipse_point(32, 104, 27, 12, phase, &ox0, &oy0);
        dh_ellipse_point(32, 104, 27, 12, phase + 1u, &ox1, &oy1);
        dh_ellipse_point(32, 104, 23, 9, phase, &ix0, &iy0);
        dh_ellipse_point(32, 104, 23, 9, phase + 1u, &ix1, &iy1);
        kso_line(c, ox0, oy0, ox1, oy1, true);
        kso_line(c, ix0, iy0, ix1, iy1, true);
        if ((phase & 3u) == 0u) kso_line(c, ox0, oy0, ix0, iy0, true);
    }

    /* Branching hairline cracks keep the basin dry rather than watery. */
    kso_line(c, 17, 98, 25, 102, true);
    kso_line(c, 25, 102, 22, 107, true);
    kso_line(c, 46, 98, 39, 103, true);
    kso_line(c, 39, 103, 44, 108, true);
    kso_line(c, 30, 114, 34, 109, true);
}

/* A Bayer-dithered ellipse grows with descent; density falls off toward the
 * rim so the shadow reads as a soft penumbra rather than a hard checker. */
static void dh_shadow(kso_canvas_t *c, const dh_motion_t *m) {
    int rx = 3 + m->descent / 4;
    int ry = 1 + m->descent / 14;

    for (int dy = -ry; dy <= ry; dy++) {
        for (int dx = -rx; dx <= rx; dx++) {
            int d2 = dx * dx * ry * ry + dy * dy * rx * rx;
            int r2 = rx * rx * ry * ry;
            if (d2 <= r2) {
                int level = 16 - (d2 * 8) / (r2 + 1);
                dither_px(c, 32 + dx, 108 + dy, level, true);
            }
        }
    }
}

/* Rotate a local curve through right/down/left/up without a sprite transform. */
static void dh_trout_point(int x, int y, int lx, int ly, int dir,
                           int *px, int *py) {
    switch (dir & 3) {
        case 0:
            *px = x + lx;
            *py = y + ly;
            break;
        case 1:
            *px = x - ly;
            *py = y + lx;
            break;
        case 2:
            *px = x - lx;
            *py = y - ly;
            break;
        default:
            *px = x + ly;
            *py = y - lx;
            break;
    }
}

/* Nine pixels make an original tiny curved sandtrout with a head and tail. */
static void dh_sandtrout(kso_canvas_t *c, int x, int y, int dir, uint32_t phase) {
    int bend = kso_sin32(phase) * 2 / 127;

    for (int i = 0; i < 7; i++) {
        int px, py;
        int lx = DH_TROUT_LX[i];
        int ly = DH_TROUT_LY[i];
        if (i >= 2 && i <= 4) ly += bend;
        dh_trout_point(x, y, lx, ly, dir, &px, &py);
        kso_px(c, px, py, true);
    }

    int px, py;
    dh_trout_point(x, y, 3, 0, dir, &px, &py);
    kso_px(c, px, py, true);
    dh_trout_point(x, y, -4, 1, dir, &px, &py);
    kso_px(c, px, py, true);
}

/* Original thick shepherd-curve silhouette: eye, notched shaft, hooked arc. */
static void dh_hook(kso_canvas_t *c, int hx, int top) {
    int cx = hx + 8;
    int cy = top + 23;
    int prev_ix = 0, prev_iy = 0, prev_ox = 0, prev_oy = 0;

    kso_fill_circle(c, hx, top + 3, 4, true);
    kso_fill_circle(c, hx, top + 3, 2, false);
    kso_fill_rect(c, hx - 2, top + 6, 5, 19, true);

    /* Walk from the shaft around the bottom and up to the pointed free end. */
    for (int step = 0; step <= 12; step++) {
        uint32_t phase = (uint32_t)(16 - step * 2) & 31u;
        int ix, iy, ox, oy;
        dh_ellipse_point(cx, cy, 6, 6, phase, &ix, &iy);
        dh_ellipse_point(cx, cy, 10, 10, phase, &ox, &oy);
        kso_line(c, ix, iy, ox, oy, true);
        if (step > 0) {
            kso_line(c, prev_ix, prev_iy, ix, iy, true);
            kso_line(c, prev_ox, prev_oy, ox, oy, true);
        }
        prev_ix = ix;
        prev_iy = iy;
        prev_ox = ox;
        prev_oy = oy;
    }

    kso_line(c, prev_ix, prev_iy, hx + 8, top + 10, true);
    kso_line(c, prev_ox, prev_oy, hx + 8, top + 10, true);
    kso_px(c, hx, top + 12, false);
    kso_px(c, hx, top + 16, false);
    kso_px(c, hx, top + 20, false);
}

static void dh_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    dh_motion_t m = dh_motion_of(s);
    int sway_amp = m.active ? 2 + m.energy / 2 : 1;
    int hx = 32 + kso_sin32(s->now_ms / 300u) * sway_amp / 127;
    int top = 20 + m.descent;
    /* Follow-through: the sandtrout react one frame (100 ms) after the hook. */
    uint32_t trout_ms = m.active && s->now_ms >= 100u ?
                        s->now_ms - 100u : s->now_ms;

    kso_draw_text_centered(c, 32, 1, "MAKER RITE", true);
    kso_hline(c, 4, 10, 56, true);
    kso_fill_circle(c, 32, 14, 2, true);

    dh_basin(c);
    dh_shadow(c, &m);
    dh_sandtrout(c, 32, 95, 0, trout_ms / 200u);
    dh_sandtrout(c, 15, 105, 0, trout_ms / 200u + 5u);
    dh_sandtrout(c, 47, 108, 2, trout_ms / 200u + 11u);

    kso_line(c, 32, 15, hx, top - 1, true);
    dh_hook(c, hx, top);

    kso_fill_rect(c, 0, 118, 64, 10, false);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    dh_draw_u32(c, 24, 120, s->wpm);
    for (int i = 0; i < 4; i++) {
        int x = 46 + i * 4;
        kso_rect(c, x, 121, 3, 5, true);
        if (m.descent >= (i + 1) * 10) {
            kso_fill_rect(c, x + 1, 122, 1, 3, true);
        }
    }
}

/* Broken bands above the cutaway widen and drop with the surface hook. */
static void dh_shadow_bands(kso_canvas_t *c, const kso_state_t *s,
                            const dh_motion_t *m) {
    for (int band = 0; band < 3; band++) {
        int wave = kso_sin32(s->now_ms / 300u + (uint32_t)band * 5u);
        int cx = 32 + wave * 3 / 127;
        int y = 13 + band * 6 + m->descent / 18;
        int span = 11 + band * 5 + m->descent / 5 + wave / 32;

        kso_hline(c, cx - span, y, span - 3, true);
        kso_hline(c, cx + 4, y, span - 3, true);
        kso_px(c, cx - 1, y + 1, true);
        kso_px(c, cx + 1, y + 1, true);
        if (band == 1) {
            kso_px(c, cx - span, y + 2, true);
            kso_px(c, cx + span, y + 2, true);
        }
    }
}

/* Fixed mineral flecks plus two slow integer-sine strata lines. */
static void dh_strata(kso_canvas_t *c, const kso_state_t *s) {
    for (uint32_t i = 0u; i < 24u; i++) {
        uint32_t h = dh_hash(i * 2u + 41u);
        int x = (int)(h & 63u);
        int y = 36 + (int)(dh_hash(i * 2u + 42u) % 51u);
        kso_px(c, x, y, true);
        if ((h & 3u) == 0u) kso_px(c, x + 1, y, true);
    }

    for (int x = 0; x < 64; x += 2) {
        int y0 = 35 + kso_sin32(s->now_ms / 400u + (uint32_t)(x / 3)) * 2 / 127;
        int y1 = 87 + kso_sin32(s->now_ms / 500u + (uint32_t)(x / 4) + 9u) * 2 / 127;
        kso_px(c, x, y0, true);
        kso_px(c, x + 1, y1, true);
    }
}

static void dh_ripples(kso_canvas_t *c, const kso_state_t *s) {
    int pulse = (kso_sin32(s->now_ms / 200u) + 127) / 64;

    for (int ring = 0; ring < 2; ring++) {
        int rx = 10 + ring * 5 + pulse;
        int ry = 6 + ring * 3 + pulse / 2;
        for (uint32_t phase = (uint32_t)ring * 2u; phase < 32u; phase += 4u) {
            int x0, y0, x1, y1;
            dh_ellipse_point(32, 61, rx, ry, phase, &x0, &y0);
            dh_ellipse_point(32, 61, rx, ry, phase + 1u, &x1, &y1);
            kso_line(c, x0, y0, x1, y1, true);
        }
    }
}

/* Six curves point inward; a lowering hook also tightens their gathering. */
static void dh_trout_ring(kso_canvas_t *c, const kso_state_t *s,
                          const dh_motion_t *m) {
    int rx = 23 - m->descent / 10;
    int ry = 19 - m->descent / 16;

    /* Follow-through: the gathering lags the hook by one frame (100 ms). */
    uint32_t lag = m->active && s->now_ms >= 100u ? s->now_ms - 100u : s->now_ms;
    uint32_t age = s->last_press_ms != 0u ?
                   s->now_ms - s->last_press_ms : 10000u;
    for (int i = 0; i < 6; i++) {
        uint32_t angle = (uint32_t)i * 5u + 2u;
        int dx = kso_sin32(angle + 8u) * rx / 127;
        int dy = kso_sin32(angle) * ry / 127;
        /* Stagger: a startle wave radiates from the struck droplet — pairs
         * of trout jump outward every 100 ms (300 ms total, under the
         * 500 ms cap), each jump easing out and back over 200 ms. */
        uint32_t delay = (uint32_t)(i / 2) * 100u;
        int startle = 0;
        if (age >= delay && age < delay + 200u) {
            uint32_t t = age - delay;
            int p = t < 100u ? progress256(t, 100u)
                             : progress256(delay + 200u - age, 100u);
            startle = (ease_out(p) * 2) / 256;
        }
        int x = 32 + dx + kso_sin32(lag / 300u + (uint32_t)i * 3u) * 2 / 127 +
                (dx > 0 ? startle : -startle);
        int y = 61 + dy + kso_sin32(lag / 300u + (uint32_t)i * 7u) * 2 / 127 +
                (dy > 0 ? startle : -startle);
        int adx = dx < 0 ? -dx : dx;
        int ady = dy < 0 ? -dy : dy;
        int dir;

        if (adx > ady) dir = dx > 0 ? 2 : 0;
        else dir = dy > 0 ? 3 : 1;
        dh_sandtrout(c, x, y, dir, lag / 200u + (uint32_t)i * 5u);
    }
}

static void dh_mod_tab(kso_canvas_t *c, int x, int y, char label, bool active) {
    char text[2] = {label, '\0'};

    if (active) {
        kso_fill_round_rect(c, x, y, 14, 11, 2, true);
        kso_draw_text_centered(c, x + 7, y + 2, text, false);
    } else {
        kso_round_rect(c, x, y, 14, 11, 2, true);
        kso_draw_text_centered(c, x + 7, y + 2, text, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    dh_motion_t m = dh_motion_of(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "-";

    kso_draw_text_centered(c, 32, 1, "SUBSURFACE", true);
    kso_hline(c, 0, 10, 64, true);
    dh_shadow_bands(c, s, &m);
    dh_strata(c, s);
    dh_ripples(c, s);
    dh_trout_ring(c, s, &m);

    kso_blit_mask(c, 29, 56, 7, 9, DH_DROPLET, true);
    kso_px(c, 30, 59, false);
    kso_px(c, 30, 60, false);

    /* Opaque bottom panel keeps the subsurface art out of the ritual tabs. */
    kso_fill_rect(c, 0, 93, 64, 35, false);
    kso_hline(c, 0, 93, 64, true);
    kso_round_rect(c, 1, 96, 29, 11, 2, true);
    kso_draw_text(c, 3, 98, "L", true);
    dh_draw_u32(c, 11, 98, s->layer);
    kso_round_rect(c, 32, 96, 31, 11, 2, true);
    kso_draw_marquee_centered(c, 34, 27, 98, lname, s->now_ms, true);

    dh_mod_tab(c, 1, 109, 'C', (s->mods & KSO_MOD_CTRL) != 0);
    dh_mod_tab(c, 17, 109, 'S', (s->mods & KSO_MOD_SHIFT) != 0);
    dh_mod_tab(c, 33, 109, 'A', (s->mods & KSO_MOD_ALT) != 0);
    dh_mod_tab(c, 49, 109, 'G', (s->mods & KSO_MOD_GUI) != 0);

    kso_hline(c, 0, 120, 64, true);
    kso_draw_text(c, 1, 121, "KEY", true);
    kso_vline(c, 19, 121, 7, true);
    kso_vline(c, 63, 121, 7, true);
    kso_draw_marquee_centered(c, 21, 42, 121, key, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
