// Animation: always
/*
 * PoC 79 — "Gauntlet Snap" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a stateless, integer-only superhero homage driven by now_ms.
 * WPM shortens the common snap cycle; modifier bits flare the gem swatches.
 * The artwork is an original geometric gauntlet, not a character sprite.
 *
 * Left:  an angular gauntlet close-up with six 5x5 dither-textured gems.
 *        Their patterns pulse out of phase. On the cycle beat the fingers
 *        fold, a flash fires, and a dashed energy ring expands outward.
 * Right: a deterministic universe starfield. A hash chooses one star from
 *        each pair to become upward-drifting dust after the snap; the other
 *        half remains as stars. Dust fades away and the stars fade back in.
 *
 * Motion: decelerate (ease-out) family — snap-ring expansion, dust rise and
 *         finger reopen; ease-in on the finger close into the snap.
 *         Hero = the snap (eased finger fold, flash core, expanding ring);
 *         support = gem pulses and press sparks; texture = starfield twinkle
 *         and body bob. Anticipation: open fingers dip 1 px for 100 ms before
 *         the ease-in close. Follow-through: the dashed ring keeps expanding
 *         500 ms after the flash core fades, and dust motes Bayer-fade out.
 *         Stagger: each selected star breaks into dust 100 ms apart (cap
 *         500 ms). All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define MV_CYCLE_MS       4800u
#define MV_SNAP_MS        1000u
#define MV_DUST_MS        2600u
#define MV_RESTORE_MS      600u
#define MV_STAR_COUNT       32u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Easing on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
 * ordered dither simulates opacity on the 1-bit panel.
 * ------------------------------------------------------------------------ */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Bayer-dithered line; pixels thin out as level drops from 16 to 0. */
static void dither_line(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    int steps = ax > ay ? ax : ay;
    if (steps == 0) {
        dither_px(c, x0, y0, level);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        dither_px(c, x0 + dx * i / steps, y0 + dy * i / steps, level);
    }
}

/* Six original 5x5 1bpp dither swatches, row-major and MSB-first. */
static const uint8_t MV_GEM_DITHER[6][5] = {
    {0xA8, 0x50, 0xA8, 0x50, 0xA8}, /* checker */
    {0x88, 0x00, 0x20, 0x00, 0x88}, /* dots */
    {0xC0, 0x60, 0x30, 0x18, 0x08}, /* diagonals */
    {0xA8, 0xF8, 0xA8, 0xF8, 0xA8}, /* cross-hatch */
    {0x20, 0x00, 0x00, 0x00, 0x88}, /* sparse */
    {0xE8, 0xD8, 0xF8, 0xE8, 0xD8}  /* dense */
};

/* Bits added or removed at the extremes of each gem's pulse. */
static const uint8_t MV_GEM_PULSE[5] = {
    0x88, 0x40, 0x20, 0x10, 0x88
};

/* A tiny original four-point spark, also row-major MSB-first 1bpp. */
static const uint8_t MV_SPARK[5] = {
    0x20, 0x20, 0xF8, 0x20, 0x20
};

/* The cycle is fixed for a given WPM, and gets shorter as typing quickens.
 * The WPM shortening is quantized to whole 100 ms frames. */
static uint32_t mv_cycle_ms(const kso_state_t *s) {
    uint32_t wpm = s->wpm;
    if (wpm > 120u) wpm = 120u;
    return MV_CYCLE_MS - ((wpm * 8u + 50u) / 100u) * 100u;
}

/* Deterministic hash for placement and for choosing one star per pair. */
static uint32_t mv_hash(uint32_t i, uint32_t salt) {
    uint32_t h = (i * 2654435761u + salt * 97u) >> 24;
    h ^= h >> 3;
    h *= 0x85EBCA6Bu;
    return h >> 24;
}

static void mv_draw_wpm(kso_canvas_t *c, int y, uint8_t wpm) {
    char text[8] = {'W', 'P', 'M', ' ', '0', '0', '0', '\0'};
    text[4] = (char)('0' + (wpm / 100u) % 10u);
    text[5] = (char)('0' + (wpm / 10u) % 10u);
    text[6] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, y, text, true);
}

/* A circle made from connected integer sine samples, optionally dashed. */
static void mv_energy_ring(kso_canvas_t *c, int cx, int cy, int radius,
                           uint32_t dash_phase, bool dashed) {
    int old_x = cx + kso_sin32(0u) * radius / 127;
    int old_y = cy + kso_sin32(8u) * radius / 127;
    for (uint32_t i = 1u; i <= 32u; i++) {
        int x = cx + kso_sin32(i) * radius / 127;
        int y = cy + kso_sin32(i + 8u) * radius / 127;
        if (!dashed || ((i + dash_phase) & 1u) == 0u) {
            kso_line(c, old_x, old_y, x, y, true);
        }
        old_x = x;
        old_y = y;
    }
}

/* One textured gem. The local rows only modify a copy of the const mask. */
static void mv_draw_gem(kso_canvas_t *c, int x, int y, unsigned gem,
                        uint32_t phase, uint8_t mods) {
    int pulse = kso_sin32(phase + (uint32_t)gem * 5u);
    uint8_t rows[5];
    for (unsigned row = 0; row < 5u; row++) {
        uint8_t bits = MV_GEM_DITHER[gem][row];
        if (pulse > 40) bits |= MV_GEM_PULSE[row];
        else if (pulse < -40) bits &= (uint8_t)~MV_GEM_PULSE[row];
        rows[row] = bits;
    }

    kso_fill_rect(c, x - 1, y - 1, 7, 7, false);
    kso_rect(c, x - 1, y - 1, 7, 7, true);
    kso_blit_mask(c, x, y, 5, 5, rows, true);

    /* The halo and the dither itself breathe on different sine phases. */
    if (pulse > 82) {
        kso_px(c, x - 2, y - 2, true);
        kso_px(c, x + 6, y - 2, true);
        kso_px(c, x - 2, y + 6, true);
        kso_px(c, x + 6, y + 6, true);
    }
    if (mods != 0u) {
        int len = 2 + (int)(mods & 3u);
        kso_hline(c, x - 1 - len, y + 2, len, true);
        kso_hline(c, x + 6, y + 2, len, true);
        kso_vline(c, x + 2, y - 1 - len, len, true);
        kso_vline(c, x + 2, y + 6, len, true);
    }
}

/* Two parallel edge lines and a joint make an original segmented finger. */
static void mv_finger(kso_canvas_t *c, int base_x, int base_y,
                      int tip_x, int tip_y) {
    int mid_x = (base_x + tip_x) / 2;
    int mid_y = (base_y + tip_y) / 2;
    kso_line(c, base_x - 2, base_y, mid_x - 2, mid_y, true);
    kso_line(c, base_x + 2, base_y, mid_x + 2, mid_y, true);
    kso_line(c, mid_x - 2, mid_y, tip_x - 2, tip_y, true);
    kso_line(c, mid_x + 2, mid_y, tip_x + 2, tip_y, true);
    kso_line(c, mid_x - 2, mid_y, mid_x + 2, mid_y, true);
    kso_line(c, tip_x - 2, tip_y, tip_x + 2, tip_y, true);
}

/* Fold 0..256 (0 = open, 256 = snapped shut) on an eased timeline:
 * final 100 ms of the cycle: ease-in close accelerating into the snap;
 * first 200 ms: closed hold while the flash fires;
 * next 200 ms: ease-out reopen settling back to rest.
 * `antic` flags the 100 ms counter-dip before the close begins. */
static int mv_fold(uint32_t phase, uint32_t cycle_ms, int *antic) {
    *antic = (phase >= cycle_ms - 200u && phase < cycle_ms - 100u) ? 1 : 0;
    if (phase >= cycle_ms - 100u) {
        return ease_in((int)((phase - (cycle_ms - 100u)) * 256u / 100u));
    }
    if (phase < 200u) return 256;
    if (phase < 400u) {
        return 256 - ease_out((int)((phase - 200u) * 256u / 200u));
    }
    return 0;
}

static void mv_gauntlet_body(kso_canvas_t *c, uint32_t now_ms, int fold, int antic) {
    int bob = kso_sin32(now_ms / 200u) * 2 / 127;
    static const int bases[4] = {15, 26, 37, 48};

    /* Broad cuff and an angular palm, with dark inset panels. */
    kso_fill_round_rect(c, 17, 89, 30, 23, 4, true);
    kso_fill_round_rect(c, 20, 92, 24, 17, 3, false);
    kso_hline(c, 20, 98, 24, true);
    kso_hline(c, 20, 104, 24, true);
    kso_px(c, 22, 95, true);
    kso_px(c, 42, 95, true);

    kso_fill_round_rect(c, 12, 42, 40, 50, 7, true);
    kso_fill_round_rect(c, 15, 45, 34, 44, 5, false);
    kso_hline(c, 18, 49, 28, true);
    for (int i = 0; i < 4; i++) kso_px(c, bases[i], 49, true);

    /* Open fingers point upward; the eased fold closes them toward the palm.
     * `antic` dips the open tips 1 px as the pre-snap counter-move. */
    for (int i = 0; i < 4; i++) {
        int open_tx = bases[i];
        int open_ty = 19 + (i & 1) * 3 + bob + antic;
        int shut_tx = 32 + (bases[i] - 32) / 2;
        int shut_ty = 39 + (i & 1);
        int tip_x = open_tx + (shut_tx - open_tx) * fold / 256;
        int tip_y = open_ty + (shut_ty - open_ty) * fold / 256;
        mv_finger(c, bases[i], 46, tip_x, tip_y);
    }
    if (fold > 128) {
        kso_line(c, 13, 64, 23, 56, true);
        kso_line(c, 15, 67, 25, 59, true);
        kso_line(c, 23, 56, 25, 59, true);
    } else {
        kso_line(c, 13, 64, 7, 45 + bob, true);
        kso_line(c, 15, 67, 9, 48 + bob, true);
        kso_line(c, 7, 45 + bob, 9, 48 + bob, true);
    }
}

static void mv_snap_effect(kso_canvas_t *c, uint32_t phase) {
    if (phase >= MV_SNAP_MS) return;

    /* Hero ring: ease-out expansion — fast burst, gentle settle. */
    int radius = 3 + ease_out((int)(phase * 256u / MV_SNAP_MS)) * 30 / 256;
    mv_energy_ring(c, 32, 66, radius, phase / 100u, phase >= 700u);

    /* Flash core: full for 200 ms, then a 300 ms Bayer-dithered fade.
     * Follow-through: the dashed ring outlives the core by 500 ms. */
    if (phase < 500u) {
        int level = phase < 200u ? 16 : 16 - (int)((phase - 200u) * 16u / 300u);
        int core = 5 - (int)(phase * 4u / 500u);
        int ray = 10 - (int)(phase * 8u / 500u);
        if (core > 0) {
            kso_fill_circle(c, 32, 66, core, true);
            kso_blit_mask(c, 29, 63, 5, 5, MV_SPARK, false);
        }
        for (uint32_t i = 0u; i < 8u; i++) {
            int dx = kso_sin32(i * 4u);
            int dy = kso_sin32(i * 4u + 8u);
            dither_line(c, 32 + dx * 3 / 127, 66 + dy * 3 / 127,
                        32 + dx * ray / 127, 66 + dy * ray / 127, level);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cycle_ms = mv_cycle_ms(s);
    uint32_t phase = s->now_ms % cycle_ms;
    int antic = 0;
    int fold = mv_fold(phase, cycle_ms, &antic);
    bool closed = fold > 128;
    static const int gx[2] = {21, 38};
    static const int gy[3] = {54, 67, 80};

    kso_draw_text_centered(c, 32, 2, "GAUNTLET", true);
    kso_draw_text_centered(c, 32, 11, closed ? "SNAP!" : "CHARGE", true);
    mv_gauntlet_body(c, s->now_ms, fold, antic);

    for (unsigned row = 0; row < 3u; row++) {
        for (unsigned col = 0; col < 2u; col++) {
            unsigned gem = row * 2u + col;
            mv_draw_gem(c, gx[col], gy[row], gem,
                        s->now_ms / 100u, s->mods);
        }
    }
    mv_snap_effect(c, phase);
    mv_draw_wpm(c, 119, s->wpm);
}

/* One lit star; level controls its size for twinkle and fade-in. */
static void mv_star(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    kso_px(c, x, y, true);
    if (level >= 2) {
        kso_px(c, x - 1, y, true);
        kso_px(c, x + 1, y, true);
        kso_px(c, x, y - 1, true);
        kso_px(c, x, y + 1, true);
    }
    if (level >= 3) {
        kso_px(c, x - 1, y - 1, true);
        kso_px(c, x + 1, y - 1, true);
        kso_px(c, x - 1, y + 1, true);
        kso_px(c, x + 1, y + 1, true);
    }
}

/* Exactly one member of each hash-keyed pair is selected for dust. */
static bool mv_dust_selected(uint32_t i) {
    uint32_t pick = mv_hash(i >> 1, 11u) & 1u;
    return pick == (i & 1u);
}

static void mv_starfield(kso_canvas_t *c, const kso_state_t *s, uint32_t phase) {
    for (uint32_t i = 0u; i < MV_STAR_COUNT; i++) {
        uint32_t hx = mv_hash(i, 1u);
        uint32_t hy = mv_hash(i, 2u);
        int x = 2 + (int)(hx % 60u);
        int y = 20 + (int)(hy % 84u);
        int twinkle = kso_sin32(s->now_ms / 200u + i * 3u);
        int level = 1 + (twinkle > 15) + (twinkle > 95);

        if (!mv_dust_selected(i)) {
            mv_star(c, x, y, level);
            continue;
        }

        /* Stagger: each selected star breaks into dust 100 ms after the
         * previous one, capped at 500 ms total. */
        uint32_t start = (i % 5u) * 100u;
        if (phase < start) {
            mv_star(c, x, y, level);
            continue;
        }
        uint32_t age = phase - start;

        if (phase < MV_DUST_MS) {
            /* Ease-out rise: motes drift up fast, then settle as they fade. */
            int drift = ease_out((int)(age * 256u / MV_DUST_MS)) *
                        (int)(12u + hx % 12u) / 256;
            int dx = kso_sin32(age / 100u + i * 2u) * 4 / 127;
            int dust_x = x + dx;
            int dust_y = y - drift;
            /* Bayer fade: motes thin out over the second half of the drift. */
            int fade = age < MV_DUST_MS / 2u ? 16
                     : 16 - (int)((age - MV_DUST_MS / 2u) * 16u / (MV_DUST_MS / 2u));
            if (age < 200u && ((age / 100u + i) & 1u) == 0u) {
                mv_star(c, x, y, 1);
            }
            dither_px(c, dust_x, dust_y, fade);
            if ((hx & 3u) != 0u) dither_px(c, dust_x + 1, dust_y - 1, fade);
            if (age < 500u) dither_px(c, dust_x - 1, dust_y + 1, fade);
        } else {
            /* A short ordered flicker restores the star before the next snap. */
            uint32_t restore = phase - MV_DUST_MS;
            if (restore < MV_RESTORE_MS && ((restore / 100u + i) & 1u) == 0u) {
                level = 0;
            } else if (restore < 200u) {
                level = 1;
            } else if (restore < 500u) {
                level = 2;
            }
            mv_star(c, x, y, level);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % mv_cycle_ms(s);
    kso_draw_text_centered(c, 32, 2, "STARFIELD", true);
    kso_draw_text_centered(c, 32, 11, phase < MV_DUST_MS ? "DUST" : "STARS", true);
    mv_starfield(c, s, phase);

    /* A small synchronized spark marks the beat without hiding the field. */
    if (phase < 200u) {
        kso_blit_mask(c, 29, 19, 5, 5, MV_SPARK, true);
    }
    kso_hline(c, 4, 109, 56, true);
    kso_draw_text_centered(c, 32, 112,
                           phase < MV_DUST_MS ? "HALF DUST" : "HALF STARS", true);
    mv_draw_wpm(c, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
