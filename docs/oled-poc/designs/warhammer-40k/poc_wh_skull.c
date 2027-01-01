// Animation: balanced
/*
 * PoC 53 — "Servo Skull" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and
 * sleep after 60 s. Everything is derived from the state snapshot. A recent
 * press energizes the optic and launches a sweeping scan beam; all periodic
 * motion uses the integer sine. The artwork is an original geometric design.
 *
 * Motion: ease-in-out on the scan sweep, ease-out on the anticipation dip
 * recovery, ease-in on the surge and beam-tail fades; Bayer dither for all
 * fades. HERO: the press scan — the skull dips 1 px on the press frame
 * (anticipation), the optic surges (Bayer-fading over its last 100 ms), and
 * the beam endpoint sweeps left-to-right on an ease-in-out curve. Follow-
 * through: the endpoint marker lingers 100 ms after the beam, Bayer-fading.
 * SUPPORT: on the right, the three optics flare in a 100 ms stagger
 * (300 ms cap). TEXTURE: hover dither, bob and drift (continuous loops).
 * Beat durations are multiples of 100 ms.
 *
 * Left:  one large bobbing servo-skull with a domed cranium, dithered optic,
 *        blinking antenna, jaw grille, hover-thruster dither, and scan beam.
 * Right: three small servo-skulls on independent sine drifts, a SCANNING
 *        marquee, a last_key target designation, and a WPM readout.
 */
#include "oled_canvas.h"

#define SKULL_BEAM_MS 900u
#define SKULL_SMALL_W 16
#define SKULL_SMALL_H 19

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits and fade-outs. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): for sweeps and repositions. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return (256 - ease_out(256 - t * 2)) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Original 16x19 line-art servo-skull, row-major and MSB-first. */
static const uint8_t SMALL_SKULL[SKULL_SMALL_H][2] = {
    {0x00, 0x08}, /* antenna tip */
    {0x00, 0x08},
    {0x00, 0x10},
    {0x00, 0x10},
    {0x07, 0xf0}, /* domed cranium */
    {0x18, 0x18},
    {0x20, 0x04},
    {0x43, 0xc2}, /* optic crown */
    {0x44, 0x22},
    {0x44, 0x22}, /* optic center is animated separately */
    {0x44, 0x22},
    {0x43, 0xc2},
    {0x40, 0x02},
    {0x3f, 0xfc},
    {0x14, 0x98}, /* jaw grille */
    {0x14, 0x98},
    {0x14, 0x98},
    {0x14, 0x98},
    {0x0f, 0xf0},
};

static const int8_t SMALL_ORIGINS[3][2] = {
    {6, 26}, {24, 47}, {42, 68}
};

static void draw_wpm(kso_canvas_t *c, int cx, int y, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, cx, y, text, true);
}

/* Checkerboard dither inside the cleared lens; a fresh press fills its core.
 * surge_op (0..16) is the press surge opacity: solid, then Bayer-fading. */
static void optic_glow(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                       int surge_op) {
    uint32_t tick = now_ms / 100u;
    int wave = kso_sin32(now_ms / 105u);
    int radius = 3 + (wave + 127) / 254;
    if (surge_op > 8) radius = 4;

    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > radius * radius) continue;
            if (surge_op > 0 && d2 <= 4) {
                /* Press surge fills the core; it Bayer-fades when it ends. */
                if (bayer_lit(cx + dx, cy + dy, surge_op)) {
                    kso_px(c, cx + dx, cy + dy, true);
                }
            } else if (((cx + dx + cy + dy + (int)(tick & 1u)) & 1) == 0) {
                kso_px(c, cx + dx, cy + dy, true);
            }
        }
    }
    kso_px(c, cx - 2, cy - 2, true);
}

/* Large original servo-skull: a 42-pixel cranium/jaw assembly plus antenna. */
static void large_skull(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                        int surge_op) {
    /* Antenna and its separately blinking tip. */
    kso_line(c, cx + 9, cy - 11, cx + 14, cy - 23, true);
    kso_fill_rect(c, cx + 7, cy - 13, 5, 3, true);
    if (kso_sin32(now_ms / 150u + 4u) > 0) {
        kso_px(c, cx + 14, cy - 24, true);
        kso_px(c, cx + 13, cy - 24, true);
        kso_px(c, cx + 15, cy - 24, true);
        kso_px(c, cx + 14, cy - 25, true);
    }

    /* Filled outer armour with a cleared inset face panel. */
    kso_fill_circle(c, cx, cy, 16, true);
    kso_fill_rect(c, cx - 16, cy, 33, 13, true);
    kso_fill_circle(c, cx, cy - 1, 12, false);
    kso_fill_rect(c, cx - 12, cy - 1, 25, 11, false);

    /* Angular brow, cheek struts, and dark rivets keep the dome mechanical. */
    kso_line(c, cx - 10, cy - 7, cx - 6, cy - 11, true);
    kso_line(c, cx + 10, cy - 7, cx + 6, cy - 11, true);
    kso_hline(c, cx - 6, cy - 11, 13, true);
    kso_line(c, cx - 11, cy + 5, cx - 8, cy + 11, true);
    kso_line(c, cx + 11, cy + 5, cx + 8, cy + 11, true);
    kso_px(c, cx - 14, cy + 1, false);
    kso_px(c, cx + 14, cy + 1, false);
    kso_px(c, cx - 14, cy + 5, false);
    kso_px(c, cx + 14, cy + 5, false);

    /* One cyclopean optic lens, not a pair of organic eye sockets. */
    kso_fill_circle(c, cx, cy - 1, 7, true);
    kso_fill_circle(c, cx, cy - 1, 5, false);
    optic_glow(c, cx, cy - 1, now_ms, surge_op);

    /* Armoured jaw with a cleared grille and vertical teeth-like bus bars. */
    kso_fill_round_rect(c, cx - 11, cy + 12, 23, 14, 3, true);
    kso_fill_rect(c, cx - 8, cy + 15, 17, 8, false);
    for (int x = -6; x <= 6; x += 3) {
        kso_vline(c, cx + x, cy + 15, 8, true);
    }
    kso_hline(c, cx - 8, cy + 19, 17, true);
}

/* A fading checkerboard exhaust cone, reseeded deterministically each tick. */
static void hover_dither(kso_canvas_t *c, int cx, int top, uint32_t now_ms) {
    uint32_t tick = now_ms / 60u;
    int spread = 9 + (kso_sin32(now_ms / 110u + 8u) + 127) / 64;

    kso_hline(c, cx - 10, top, 5, true);
    kso_hline(c, cx + 6, top, 5, true);
    for (int row = 1; row <= 6; row++) {
        int half = spread - row;
        if (half < 2) continue;
        for (int x = cx - half; x <= cx + half; x++) {
            uint32_t i = (uint32_t)(row * 37 + x - cx + 16);
            uint32_t h = i * 2654435761u + 97u + tick * 2246822519u;
            uint32_t density = (uint32_t)(96 - row * 12);
            if (((x + row + (int)(tick & 1u)) & 1) == 0 &&
                (h >> 24) % 100u < density) {
                kso_px(c, x, top + row, true);
            }
        }
    }
}

/* One-pixel press beam; its endpoint sweeps left-to-right on an ease-in-out
 * curve (a deliberate scan, not a sine wobble). During the 100 ms tail after
 * SKULL_BEAM_MS only the endpoint marker remains, Bayer-fading (follow-
 * through). */
static void scan_beam(kso_canvas_t *c, int cx, int start_y, uint32_t age) {
    const int end_y = 108;
    int sweep = ease_in_out((int)(age * 256u / SKULL_BEAM_MS));
    int target_x = cx - 28 + sweep * 56 / 256;
    if (age < SKULL_BEAM_MS) {
        kso_line(c, cx, start_y, target_x, end_y, true);
        kso_hline(c, target_x - 2, end_y, 5, true);
        kso_px(c, target_x, end_y - 2, true);
        kso_px(c, target_x, end_y + 2, true);
    } else {
        int opacity = 16 - ease_in((int)((age - SKULL_BEAM_MS) * 256u / 100u)) * 16 / 256;
        if (bayer_lit(target_x, end_y, opacity)) {
            kso_hline(c, target_x - 2, end_y, 5, true);
        }
    }
}

static void left_frame(kso_canvas_t *c) {
    kso_hline(c, 3, 20, 8, true);
    kso_vline(c, 3, 20, 6, true);
    kso_hline(c, 53, 20, 8, true);
    kso_vline(c, 60, 20, 6, true);
    kso_hline(c, 3, 102, 8, true);
    kso_vline(c, 3, 97, 6, true);
    kso_hline(c, 53, 102, 8, true);
    kso_vline(c, 60, 97, 6, true);
}

static void small_skull(kso_canvas_t *c, int x, int y, uint32_t now_ms, int index,
                        bool flare) {
    uint32_t rate = 80u + (uint32_t)index * 25u;
    kso_blit_mask(c, x, y, SKULL_SMALL_W, SKULL_SMALL_H, SMALL_SKULL[0], true);
    kso_px(c, x + 7, y + 9, true);
    if (flare) {
        /* Staggered optic flare with a subtle Bayer halo. */
        kso_px(c, x + 8, y + 9, true);
        kso_px(c, x + 7, y + 8, true);
        kso_px(c, x + 8, y + 8, true);
        for (int dy = -2; dy <= 2; dy++) {
            for (int dx = -2; dx <= 2; dx++) {
                if (bayer_lit(x + 8 + dx, y + 9 + dy, 6)) {
                    kso_px(c, x + 8 + dx, y + 9 + dy, true);
                }
            }
        }
    } else if (kso_sin32(now_ms / rate + (uint32_t)index * 5u) > 0) {
        kso_px(c, x + 8, y + 9, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int bob = (kso_sin32(s->now_ms / 110u) * 3) / 127;
    int cy = 58 + bob;
    uint32_t age = s->now_ms - s->last_press_ms;
    bool pressed = s->last_press_ms != 0u;
    int surge_op = 0;

    /* Anticipation: dip 1 px on the press frame, ease back over the next
     * frame as the beam's slow start begins. */
    if (pressed && age < 200u) {
        cy += age < 100u ? 1
                         : 1 - ease_out((int)((age - 100u) * 256u / 100u)) / 256;
    }
    /* Optic surge: solid for 300 ms, then Bayer-fades over 100 ms. */
    if (pressed && age < 400u) {
        surge_op = age < 300u ? 16
                              : 16 - ease_in((int)((age - 300u) * 256u / 100u)) * 16 / 256;
    }

    kso_draw_text_centered(c, 32, 2, "SERVO-01", true);
    kso_draw_text_centered(c, 32, 11, "AUGUR LINK", true);
    left_frame(c);
    hover_dither(c, 32, cy + 28, s->now_ms);
    large_skull(c, 32, cy, s->now_ms, surge_op);
    if (pressed && age < SKULL_BEAM_MS + 100u) {
        scan_beam(c, 32, cy + 6, age);
    }

    kso_hline(c, 0, 113, 64, true);
    draw_wpm(c, 32, 119, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *target = s->last_key[0] == '\0' ? "NO TARGET" : s->last_key;

    kso_draw_text_centered(c, 32, 2, "SERVO NET", true);
    draw_wpm(c, 32, 11, s->wpm);
    kso_hline(c, 4, 20, 56, true);

    uint32_t age = s->now_ms - s->last_press_ms;
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t rate = 150u + i * 45u;
        uint32_t phase = s->now_ms / rate + i * 9u;
        int x = (int)SMALL_ORIGINS[i][0] + (kso_sin32(phase) * 3) / 127;
        int y = (int)SMALL_ORIGINS[i][1] + (kso_sin32(phase + 8u) * 3) / 127;
        /* Support stagger: on a press the three optics flare in sequence,
         * 100 ms apart (300 ms cap). */
        bool flare = s->last_press_ms != 0u && age >= i * 100u &&
                     age < i * 100u + 200u;
        small_skull(c, x, y, s->now_ms, (int)i, flare);
    }

    kso_draw_marquee_centered(c, 2, 60, 95, "SCANNING", s->now_ms, true);
    kso_hline(c, 4, 104, 56, true);
    kso_draw_text_centered(c, 32, 106, "TARGET", true);
    kso_draw_marquee_centered(c, 2, 60, 116, target, s->now_ms, true);
    kso_hline(c, 4, 125, 56, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
