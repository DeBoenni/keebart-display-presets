// Animation: always
/*
 * PoC 225 — "Spice Harvester" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: about 10 fps while awake. Every frame is derived only from the
 * state snapshot and now_ms; there is no persistent simulation state. Recent
 * typing and WPM raise energy, speeding both intake mechanisms and increasing
 * the number of spice glints collected. All artwork is original geometry.
 *
 * Left:  a boxy side-view harvester crawls over a dotted dune ridge. Its
 *        dotted tracks scroll, a small intake drum and large circular cutter
 *        rotate, and spice motes travel from the ground into a filling hopper.
 *        A tall exhaust, tiny surveyor and bright harvested furrow give scale.
 * Right: a top-down helical auger feeds three collection bins. Left, total and
 *        right press counters fill separate batch bins; the crew layer name,
 *        exact WPM readout and throughput bar report the typing workload.
 *
 * Motion: ease-out family. HERO: the intake surge — a fresh press eases the
 * energy up over 200 ms (ease_out) and releases over 300 ms (ease_in), and
 * the whole harvester dips 1 px for one 100 ms frame first (anticipation).
 * SUPPORT: spice motes rise on eased (ease_out) arcing paths into the
 * hopper; drum, cutter, track and auger scroll at 100 ms-quantized rates;
 * the YIELD pips re-light left-to-right on a 100 ms stagger (two pips per
 * frame, 300 ms total, under the 500 ms cap) through the Bayer dither.
 * FOLLOW-THROUGH: the exhaust puffs one 100 ms frame after the press dip,
 * then the extra mote rises and fades on ease_in; the drum, cutter and
 * tracks keep settling on the eased energy release after the surge peaks.
 * TEXTURE: spice glints twinkle through a 4x4 Bayer dither; the dune ridges
 * hold still as the anchor. All durations are multiples of 100 ms; exactly
 * one hero per frame.
 */
#include "oled_canvas.h"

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

/* Original 5x5 spice glint, 3x3 mote and 5x11 surveyor, row-major MSB-first. */
static const uint8_t DH_GLINT[5] = {
    0x20, 0x20, 0xF8, 0x20, 0x20
};
static const uint8_t DH_MOTE[3] = {
    0x40, 0xE0, 0x40
};
static const uint8_t DH_SURVEYOR[11] = {
    0x20, 0x70, 0x20, 0xF8, 0x70, 0x20,
    0x20, 0x50, 0x50, 0x50, 0x88
};

static uint32_t dh_hash(uint32_t n) {
    n ^= n >> 16;
    n *= 0x9E3779B9u;
    n ^= n >> 13;
    n *= 0x85EBCA6Bu;
    n ^= n >> 16;
    return n;
}

static bool dh_recent_press(const kso_state_t *s) {
    return s->last_press_ms != 0u && s->now_ms - s->last_press_ms < 1400u;
}

/* Typing energy is 0..6: WPM supplies sustained speed, a recent press a
 * boost. HERO: the press boost eases in over 200 ms (ease_out) and releases
 * over 300 ms (ease_in) instead of a binary +3 jump. */
static int dh_energy(const kso_state_t *s) {
    int energy = (int)(s->wpm / 18u);
    if (energy > 3) energy = 3;
    if (s->last_press_ms != 0u) {
        uint32_t age = s->now_ms - s->last_press_ms;
        if (age < 1400u) {
            int boost = ease_out(progress256(age < 200u ? age : 200u, 200u)) * 3 / 256;
            if (age > 1100u)
                boost = boost * (256 - ease_in(progress256(age - 1100u, 300u))) / 256;
            energy += boost;
        }
    }
    if (energy > 6) energy = 6;
    return energy;
}

/* Quantized to 100 ms frames: 400/300/200/100 ms by energy band. */
static uint32_t dh_drum_phase(const kso_state_t *s) {
    uint32_t rate = 400u - (uint32_t)(dh_energy(s) / 2) * 100u;
    return s->now_ms / rate;
}

static int dh_throughput(const kso_state_t *s) {
    int value = (int)s->wpm;
    if (dh_recent_press(s)) value += 48;
    if (value > 255) value = 255;
    return value;
}

/* Unsigned decimal, no padding. */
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

/* Three-digit batch counter window; the full count still drives bin fill. */
static void dh_counter3(kso_canvas_t *c, int cx, int y, uint32_t value) {
    char buf[4];
    buf[0] = (char)('0' + (value / 100u) % 10u);
    buf[1] = (char)('0' + (value / 10u) % 10u);
    buf[2] = (char)('0' + value % 10u);
    buf[3] = '\0';
    kso_draw_text_centered(c, cx, y, buf, true);
}

static void dh_dunes(kso_canvas_t *c, const kso_state_t *s, int energy) {
    /* A small ring sun and two original sine-ridged dune lines. */
    kso_fill_circle(c, 52, 31, 6, true);
    kso_fill_circle(c, 52, 31, 4, false);
    for (int x = 0; x < 64; x++) {
        int far_y = 54 + kso_sin32((uint32_t)x * 3u + 2u) * 5 / 127;
        int near_y = 109 + kso_sin32((uint32_t)x * 2u + 7u) * 2 / 127;
        kso_px(c, x, far_y, true);
        if ((x & 3) == 0) kso_px(c, x, far_y + 1, true);
        kso_px(c, x, near_y, true);
        if ((x & 1) == 0) kso_px(c, x, near_y + 1, true);
    }

    /* Hash-placed spice twinkles; higher energy reveals a richer yield.
     * TEXTURE: each glint fades through the Bayer dither on a quantized
     * sine instead of switching binary on/off. */
    for (int i = 0; i < 4 + energy; i++) {
        uint32_t h = dh_hash((uint32_t)i * 2654435761u + 97u);
        int x = (int)(h % 59u);
        int y = 98 + (int)((h >> 8) % 11u);
        uint32_t phase = s->now_ms / 200u + (uint32_t)i * 5u;
        int level = (kso_sin32(phase) + 127) * 16 / 254;
        if (level <= 0) continue;
        if ((i & 1) == 0) {
            for (int j = 0; j < 5; j++)
                for (int k = 0; k < 5; k++)
                    if (DH_GLINT[j] & (uint8_t)(0x80u >> k))
                        dither_px(c, x + k, y + j, level, true);
        } else {
            for (int j = 0; j < 3; j++)
                for (int k = 0; k < 3; k++)
                    if (DH_MOTE[j] & (uint8_t)(0x80u >> k))
                        dither_px(c, x + k, y + j, level, true);
        }
    }
}

static void dh_furrow(kso_canvas_t *c) {
    /* Dense bright rows contrast with the sparse, unharvested spice glints. */
    kso_line(c, 0, 113, 28, 105, true);
    kso_line(c, 0, 117, 31, 108, true);
    for (int x = 1; x < 30; x += 4) {
        int y = 113 - x * 8 / 30;
        kso_vline(c, x, y, 3 + x % 3, true);
        kso_px(c, x + 1, y + 1, true);
    }
}

static void dh_harvester(kso_canvas_t *c, const kso_state_t *s,
                         int ox, int oy, int energy) {
    uint32_t phase = dh_drum_phase(s);
    uint32_t track_rate = 400u - (uint32_t)(energy / 2) * 100u;
    uint32_t track = (s->now_ms / track_rate) % 4u;

    /* Open track belt, three hubs and scrolling dots on both belt runs. */
    kso_round_rect(c, ox, oy + 43, 46, 13, 5, true);
    for (int i = 0; i < 12; i++) {
        int x = ox + 3 + (int)(((uint32_t)i * 4u + track) % 40u);
        kso_px(c, x, oy + 44, true);
        kso_px(c, x, oy + 49, true);
        kso_px(c, x, oy + 54, true);
    }
    for (int i = 0; i < 3; i++) {
        int x = ox + 10 + i * 13;
        kso_fill_circle(c, x, oy + 49, 3, true);
        kso_fill_circle(c, x, oy + 49, 1, false);
    }

    /* Tall exhaust and three sparse, sine-drifting exhaust motes. */
    kso_fill_rect(c, ox + 8, oy - 13, 4, 37, true);
    kso_fill_rect(c, ox + 6, oy - 15, 8, 3, true);
    kso_hline(c, ox + 8, oy - 7, 4, false);
    kso_hline(c, ox + 8, oy + 2, 4, false);
    for (int i = 0; i < 3; i++) {
        uint32_t age = (s->now_ms / 200u + (uint32_t)i * 5u) % 10u;
        int x = ox + 10 + kso_sin32(s->now_ms / 400u + (uint32_t)i * 7u) * 3 / 127;
        int y = oy - 17 - (int)age;
        kso_px(c, x, y, true);
        if (i == 1) kso_px(c, x + 1, y, true);
    }
    /* Follow-through: the exhaust puffs one frame (100 ms) after the press
     * dip; the extra mote then rises 1 px per frame and fades on ease_in. */
    uint32_t page = s->last_press_ms != 0u ?
                    s->now_ms - s->last_press_ms : 1000u;
    if (page >= 100u && page < 500u) {
        int level = 16 - (ease_in(progress256(page - 100u, 400u)) * 16) / 256;
        int px = ox + 10 + kso_sin32(s->now_ms / 400u + 21u) * 3 / 127;
        int py = oy - 17 - (int)((page - 100u) / 100u);
        dither_px(c, px, py, level, true);
        dither_px(c, px + 1, py, level, true);
    }

    /* Hopper fill rises with energy; cleared ribs keep its sections readable. */
    int hopper_fill = 2 + energy;
    kso_fill_rect(c, ox + 7, oy + 21 - hopper_fill, 19, hopper_fill, true);
    for (int i = 0; i < 3; i++) {
        kso_vline(c, ox + 11 + i * 6, oy + 13, 8, false);
    }
    kso_rect(c, ox + 5, oy + 11, 23, 12, true);
    kso_hline(c, ox + 3, oy + 11, 27, true);

    /* Boxy filled silhouette with a windowed, counter-rotating intake drum. */
    kso_fill_rect(c, ox + 4, oy + 23, 32, 22, true);
    kso_fill_rect(c, ox + 7, oy + 26, 15, 14, false);
    kso_rect(c, ox + 7, oy + 26, 15, 14, true);
    int drum_x = ox + 14;
    int drum_y = oy + 33;
    kso_fill_circle(c, drum_x, drum_y, 5, true);
    kso_fill_circle(c, drum_x, drum_y, 4, false);
    for (int i = 0; i < 3; i++) {
        uint32_t a = phase + 16u + (uint32_t)i * 10u;
        int dx = kso_sin32(a) * 4 / 127;
        int dy = kso_sin32(a + 8u) * 4 / 127;
        kso_line(c, drum_x, drum_y, drum_x + dx, drum_y + dy, true);
    }
    kso_px(c, drum_x, drum_y, true);
    kso_hline(c, ox + 25, oy + 28, 8, false);
    kso_hline(c, ox + 25, oy + 32, 8, false);
    kso_fill_rect(c, ox + 26, oy + 36, 5, 5, false);

    /* Open intake mouth and grille between the body and the large cutter. */
    kso_fill_rect(c, ox + 34, oy + 28, 9, 15, true);
    kso_fill_rect(c, ox + 36, oy + 30, 5, 11, false);
    for (int y = 30; y < 41; y += 3) {
        kso_hline(c, ox + 36, oy + y, 5, true);
    }

    /* Large circular cutter: two-pixel rim, six spokes and eight moving teeth. */
    int cutter_x = ox + 43;
    int cutter_y = oy + 37;
    kso_fill_circle(c, cutter_x, cutter_y, 11, true);
    kso_fill_circle(c, cutter_x, cutter_y, 9, false);
    for (int i = 0; i < 6; i++) {
        uint32_t a = phase + (uint32_t)(i * 16 / 3);
        int dx = kso_sin32(a) * 8 / 127;
        int dy = kso_sin32(a + 8u) * 8 / 127;
        kso_line(c, cutter_x, cutter_y, cutter_x + dx, cutter_y + dy, true);
    }
    for (int i = 0; i < 8; i++) {
        uint32_t a = phase + (uint32_t)i * 4u;
        int dx = kso_sin32(a) * 12 / 127;
        int dy = kso_sin32(a + 8u) * 12 / 127;
        kso_fill_rect(c, cutter_x + dx - 1, cutter_y + dy - 1, 2, 2, true);
    }
    kso_fill_circle(c, cutter_x, cutter_y, 2, true);

    /* Spice motes rise from ground to hopper on an eased (ease_out) arc:
     * fast off the ground, decelerating into the hopper, with a sine
     * perpendicular offset so the path curves instead of running straight. */
    uint32_t mote_rate = 400u - (uint32_t)(energy / 2) * 100u;
    for (int i = 0; i < 2 + energy / 2; i++) {
        uint32_t age = (s->now_ms / mote_rate + (uint32_t)i * 7u) % 20u;
        int t = ease_out((int)(age * 256u / 20u));
        int x = ox + 54 - t * 38 / 256;
        int y = oy + 54 - t * 43 / 256;
        x += kso_sin32(age + (uint32_t)i * 3u) * 2 / 127;
        y += kso_sin32(age * 2u + (uint32_t)i * 5u) * 3 / 127; /* arc */
        kso_px(c, x, y, true);
        if ((age & 3u) == 0u) kso_blit_mask(c, x - 1, y - 1, 3, 3, DH_MOTE, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = dh_energy(s);
    uint32_t age = s->last_press_ms != 0u ?
                   s->now_ms - s->last_press_ms : 1000u;
    int ox = 7 + kso_sin32(s->now_ms / 1100u) / 127;
    int oy = 53 + kso_sin32(s->now_ms / 600u + 3u) * 2 / 127;
    if (age < 100u) oy += 1; /* anticipation: 1-frame dip before the surge */

    kso_draw_text_centered(c, 32, 2, "SPICE", true);
    kso_draw_text_centered(c, 32, 11, "HARVESTER", true);
    kso_hline(c, 1, 21, 62, true);
    dh_dunes(c, s, energy);
    dh_furrow(c);
    dh_harvester(c, s, ox, oy, energy);

    /* A generic tiny surveyor and staff provide an independent scale cue. */
    kso_vline(c, 0, 96, 12, true);
    kso_blit_mask(c, 1, 97, 5, 11, DH_SURVEYOR, true);
    kso_hline(c, 0, 108, 6, true);

    kso_draw_text(c, 2, 120, "YIELD", true);
    /* SUPPORT stagger: lit pips re-light left-to-right on a 100 ms stagger
     * (two pips per frame, 300 ms total — under the 500 ms cap), each
     * fading in through the Bayer dither after a press. */
    for (int i = 0; i < 6; i++) {
        int x = 38 + i * 4;
        kso_rect(c, x, 121, 3, 5, true);
        if (i < energy) {
            uint32_t done = (uint32_t)(i / 2) * 100u + 100u;
            int level = 16;
            if (age < done) {
                level = (ease_out(progress256(age, done)) * 16) / 256;
            }
            for (int yy = 0; yy < 3; yy++) {
                dither_px(c, x + 1, 122 + yy, level, true);
            }
        }
    }
}

static void dh_auger(kso_canvas_t *c, const kso_state_t *s, int energy) {
    uint32_t phase = dh_drum_phase(s);

    /* Top-down tube, end bearings, central shaft and two helical edges. */
    kso_round_rect(c, 3, 27, 58, 27, 5, true);
    kso_fill_circle(c, 8, 40, 4, true);
    kso_fill_circle(c, 8, 40, 2, false);
    kso_fill_circle(c, 56, 40, 4, true);
    kso_fill_circle(c, 56, 40, 2, false);
    kso_hline(c, 8, 40, 48, true);
    for (int x = 9; x < 55; x++) {
        int dy = kso_sin32(phase + (uint32_t)x * 2u) * 8 / 127;
        kso_px(c, x, 40 + dy, true);
        kso_px(c, x, 40 - dy, true);
    }
    for (int i = 0; i < 7; i++) {
        int x = 10 + i * 7;
        int dy = kso_sin32(phase + (uint32_t)i * 5u) * 7 / 127;
        kso_line(c, x, 40 - dy, x + 4, 40 + dy, true);
    }

    /* More typing means more glints and a faster pass through the auger. */
    uint32_t glint_rate = 300u - (uint32_t)(energy / 3) * 100u;
    for (int i = 0; i < 2 + energy / 2; i++) {
        int x = 5 + (int)((s->now_ms / glint_rate + (uint32_t)i * 11u) % 54u);
        int y = 40 + kso_sin32(phase + (uint32_t)i * 7u) * 9 / 127;
        kso_blit_mask(c, x - 1, y - 1, 3, 3, DH_MOTE, true);
    }
}

static void dh_bin(kso_canvas_t *c, int x, int level) {
    int fill_h = level * 24 / 16;
    if (fill_h > 0) {
        int y = 94 - fill_h;
        kso_fill_rect(c, x + 2, y, 14, fill_h, true);
        for (int row = y + 3; row < 94; row += 4) {
            kso_hline(c, x + 2, row, 14, false);
        }
    }
    kso_round_rect(c, x, 66, 18, 29, 2, true);
    kso_hline(c, x - 1, 65, 20, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = dh_energy(s);
    const char *layer_name = s->layer_name[0] ? s->layer_name : "BASE";
    uint32_t total = s->left_presses + s->right_presses;

    kso_draw_text(c, 2, 2, "CREW", true);
    kso_blit_mask(c, 57, 2, 5, 5, DH_GLINT, true);
    kso_draw_marquee_centered(c, 2, 60, 11, layer_name, s->now_ms, true);
    kso_hline(c, 0, 21, 64, true);

    dh_auger(c, s, energy);
    kso_draw_text_centered(c, 11, 57, "L", true);
    kso_draw_text_centered(c, 32, 57, "T", true);
    kso_draw_text_centered(c, 53, 57, "R", true);

    /* Batch bins wrap after 16 presses; numeric windows show three digits. */
    dh_bin(c, 2, (int)(s->left_presses % 17u));
    dh_bin(c, 23, (int)(total % 17u));
    dh_bin(c, 44, (int)(s->right_presses % 17u));
    dh_counter3(c, 11, 99, s->left_presses);
    dh_counter3(c, 32, 99, total);
    dh_counter3(c, 53, 99, s->right_presses);

    kso_hline(c, 0, 108, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    dh_draw_u32(c, 26, 112, s->wpm);
    kso_rect(c, 48, 112, 14, 7, true);
    int bar = dh_throughput(s) * 12 / 255;
    if (bar > 0) kso_fill_rect(c, 49, 113, bar, 5, true);
    kso_draw_text_centered(c, 32, 121, "THROUGHPUT", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
