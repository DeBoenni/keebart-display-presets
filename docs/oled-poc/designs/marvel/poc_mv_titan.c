// Animation: always
/*
 * PoC 96 — "Cosmic Titan" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: about 10 fps while awake. Every frame is derived from now_ms
 * and the state snapshot, with no retained mutable state and integer math only.
 * A slow sine bob breathes the original geometric entity while hashed stars
 * twinkle inside its outline. Recent typing flares its eye and surges power.
 *
 * Left:  a crowned head-and-shoulders silhouette rising from the horizon.
 *        Three dashed energy rings expand behind the crown; the dark interior
 *        contains an ordered dither and fixed stars with independent twinkle.
 * Right: a low-angle crown and one large glowing eye slit against open stars.
 *        WPM fills a segmented POWER LEVEL bar, with a recent-press boost.
 *
 * Motion: decelerate (ease-out) on the energy-ring expansion; the breathing
 *         bob and twinkle are continuous ambient loops. Hero = the press
 *         surge (eye flare + power surge); support = expanding dashed rings
 *         and the power bar; texture = sky twinkle and the interior dither,
 *         whose Bayer density rises with typing power. Anticipation: the bust
 *         dips 1 px for the first 100 ms of a press before the flare.
 *         Follow-through: the eye flare trails 100 ms past the surge window
 *         and rings Bayer-fade over their second half. Stagger: the three
 *         rings emit 800 ms apart (continuous emission phasing). All
 *         durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define TITAN_HORIZON_Y 113
#define TITAN_RING_MS   2400u
#define TITAN_SURGE_MS  700u
#define TITAN_CHARGE_MS 1200u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Ease-out on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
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

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Original five-pixel star and fifteen-pixel angular eye, MSB-first rows. */
static const uint8_t TITAN_SPARK[5] = {
    0x20u, 0x20u, 0xF8u, 0x20u, 0x20u
};

static const uint8_t TITAN_EYE[10] = {
    0x07u, 0xC0u,             /* .....#####..... */
    0x1Fu, 0xF0u,             /* ...#########... */
    0xFFu, 0xFEu,             /* ############### */
    0x1Fu, 0xF0u,             /* ...#########... */
    0x07u, 0xC0u              /* .....#####..... */
};

/* Unsigned overflow is intentional: stable spatial and placement hashes. */
static uint32_t titan_hash(uint32_t n) {
    n = n * 2654435761u + 97u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    return n;
}

static int titan_bob(uint32_t now_ms) {
    return kso_sin32(now_ms / 200u) * 2 / 127;
}

/* WPM supplies 0..120; a recent press adds a decaying 20-point surge. */
static int titan_power(const kso_state_t *s) {
    uint32_t power = s->wpm;
    if (power > 120u) power = 120u;
    if (s->last_press_ms != 0u) {
        uint32_t age = s->now_ms - s->last_press_ms;
        if (age < TITAN_CHARGE_MS) {
            power += (TITAN_CHARGE_MS - age) * 20u / TITAN_CHARGE_MS;
        }
    }
    if (power > 120u) power = 120u;
    return (int)power;
}

/* Filled triangular crown spike; all geometry is original and generic. */
static bool titan_spike(int x, int y, int cx, int tip_y,
                        int base_y, int half_width) {
    int dx;
    int half;
    if (y < tip_y || y > base_y) return false;
    dx = x >= cx ? x - cx : cx - x;
    half = (y - tip_y) * half_width / (base_y - tip_y);
    return dx <= half;
}

/* Full bust in un-bobbed coordinates. The last rows extend below the horizon
 * so clipping, rather than a gap, absorbs the vertical breathing motion. */
static bool titan_full_inside(int x, int y) {
    int dx = x >= 32 ? x - 32 : 32 - x;
    int half = -1;

    if (titan_spike(x, y, 32, 20, 40, 6) ||
        titan_spike(x, y, 22, 24, 41, 5) ||
        titan_spike(x, y, 42, 24, 41, 5) ||
        titan_spike(x, y, 12, 29, 43, 5) ||
        titan_spike(x, y, 52, 29, 43, 5)) {
        return true;
    }

    if (y >= 36 && y <= 83) {
        if (y < 44) half = 13 + (y - 36) * 7 / 8;
        else if (y <= 60) half = 20;
        else if (y <= 72) half = 20 - (y - 60) * 5 / 12;
        else half = 15 - (y - 72) * 7 / 11;
    } else if (y >= 84 && y <= 90) {
        half = 7;
    } else if (y >= 91 && y <= 115) {
        if (y <= 94) half = 8 + (y - 91) * 2;
        else if (y <= 99) half = 14 + (y - 94) * 3;
        else half = 30;
    }
    return half >= 0 && dx <= half;
}

/* Close-up: only five large crown spikes and their narrow connecting band. */
static bool titan_close_inside(int x, int y) {
    int dx = x >= 32 ? x - 32 : 32 - x;
    if (titan_spike(x, y, 32, 12, 54, 7) ||
        titan_spike(x, y, 21, 19, 56, 6) ||
        titan_spike(x, y, 43, 19, 56, 6) ||
        titan_spike(x, y, 8, 29, 58, 5) ||
        titan_spike(x, y, 56, 29, 58, 5)) {
        return true;
    }
    if (y >= 52 && y <= 58) {
        int half = 22 - (y - 52) / 2;
        return dx <= half;
    }
    return false;
}

static bool titan_inside(int x, int y, bool close_up) {
    return close_up ? titan_close_inside(x, y) : titan_full_inside(x, y);
}

/* Fixed open-sky stars. The brightest become a small four-point spark. */
static void titan_sky(kso_canvas_t *c, uint32_t now_ms,
                      int y0, int y1, uint32_t salt, uint32_t count) {
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t h = titan_hash(i + salt * 97u);
        int x = (int)((h >> 24) & 63u);
        int y = y0 + (int)((h >> 16) % (uint32_t)(y1 - y0 + 1));
        int twinkle = kso_sin32(now_ms / 200u + ((h >> 8) & 31u));
        if (twinkle > 110) {
            kso_blit_mask(c, x - 2, y - 2, 5, 5, TITAN_SPARK, true);
        } else if (twinkle > -85) {
            kso_px(c, x, y, true);
        }
    }
}

/* One expanding, dashed elliptical ring sampled with the 32-step sine.
 * The dashes Bayer-fade over the second half of the ring's life. */
static void titan_ring(kso_canvas_t *c, int cx, int cy, int radius,
                       uint32_t age, uint32_t salt) {
    int ry = radius * 3 / 4;
    int level = age < TITAN_RING_MS / 2u ? 16
              : 16 - (int)((age - TITAN_RING_MS / 2u) * 16u /
                           (TITAN_RING_MS / 2u));
    for (uint32_t i = 0u; i < 32u; i++) {
        uint32_t dash = (i + age / 100u + salt * 2u) & 3u;
        bool draw = age < TITAN_RING_MS / 2u ? dash < 2u : dash == 0u;
        if (!draw) continue;
        int x = cx + kso_sin32(i) * radius / 127;
        int y = cy + kso_sin32(i + 8u) * ry / 127;
        dither_px(c, x, y, level);
    }
}

static void titan_energy_rings(kso_canvas_t *c, uint32_t now_ms, int bob) {
    for (uint32_t i = 0u; i < 3u; i++) {
        uint32_t age = (now_ms + i * (TITAN_RING_MS / 3u)) % TITAN_RING_MS;
        /* Ease-out expansion: rings burst outward, then drift to a stop. */
        int radius = 15 + ease_out((int)(age * 256u / TITAN_RING_MS)) * 25 / 256;
        titan_ring(c, 32, 45 + bob, radius, age, i);
    }
}

/* Clear the shape out of the sky, then ink its rim and ordered inner dither.
 * `tex` (0..16) sets the interior Bayer density — it rises with typing
 * power. A separate star pass follows so later clearing cannot erase arms. */
static void titan_draw_shape(kso_canvas_t *c, uint32_t now_ms,
                             int bob, bool close_up, int tex) {
    int y0 = close_up ? 12 : 20;
    int y1 = close_up ? 58 : 115;

    for (int y = y0; y <= y1; y++) {
        for (int x = 0; x < 64; x++) {
            bool edge;
            if (!titan_inside(x, y, close_up)) continue;
            kso_px(c, x, y + bob, false);
            edge = !titan_inside(x - 1, y, close_up) ||
                   !titan_inside(x + 1, y, close_up) ||
                   !titan_inside(x, y - 1, close_up) ||
                   !titan_inside(x, y + 1, close_up);
            if (edge) {
                kso_px(c, x, y + bob, true);
            } else {
                dither_px(c, x, y + bob, tex);
            }
        }
    }

    for (int y = y0; y <= y1; y++) {
        for (int x = 0; x < 64; x++) {
            uint32_t h;
            uint32_t code;
            int twinkle;
            if (!titan_inside(x, y, close_up)) continue;
            h = titan_hash((uint32_t)x + (uint32_t)y * 64u +
                           (close_up ? 0x9E37u : 0u));
            code = h >> 24;
            if ((code & 15u) != 0u) continue;
            twinkle = kso_sin32(now_ms / 200u + ((h >> 8) & 31u));
            if (twinkle <= -70) continue;
            kso_px(c, x, y + bob, true);
            if (twinkle > 108) {
                if (titan_inside(x - 1, y, close_up)) {
                    kso_px(c, x - 1, y + bob, true);
                }
                if (titan_inside(x + 1, y, close_up)) {
                    kso_px(c, x + 1, y + bob, true);
                }
                if (titan_inside(x, y - 1, close_up)) {
                    kso_px(c, x, y + bob - 1, true);
                }
                if (titan_inside(x, y + 1, close_up)) {
                    kso_px(c, x, y + bob + 1, true);
                }
            }
        }
    }
}

static void titan_left_eye(kso_canvas_t *c, const kso_state_t *s,
                           int bob, bool surge) {
    int pulse = kso_sin32(s->now_ms / 100u);
    kso_fill_rect(c, 22, 54 + bob, 21, 9, false);
    kso_line(c, 18, 51 + bob, 27, 53 + bob, true);
    kso_line(c, 46, 51 + bob, 37, 53 + bob, true);
    kso_blit_mask(c, 25, 56 + bob, 15, 5, TITAN_EYE, true);
    if (pulse > 35 || surge) {
        kso_hline(c, 23, 58 + bob, 2, true);
        kso_hline(c, 40, 58 + bob, 2, true);
    }
    if (surge) {
        kso_hline(c, 20, 58 + bob, 3, true);
        kso_hline(c, 42, 58 + bob, 3, true);
        kso_px(c, 32, 54 + bob, true);
        kso_px(c, 32, 62 + bob, true);
    }
}

/* Low-angle eye: a wide seven-row slit with pulse rays and a surge cross. */
static void titan_right_eye(kso_canvas_t *c, const kso_state_t *s,
                            int bob, bool surge) {
    bool flare = surge || kso_sin32(s->now_ms / 100u) > 70;
    kso_fill_rect(c, 14, 61 + bob, 36, 12, false);
    kso_line(c, 11, 59 + bob, 25, 62 + bob, true);
    kso_line(c, 53, 59 + bob, 39, 62 + bob, true);
    kso_hline(c, 25, 63 + bob, 15, true);
    kso_hline(c, 21, 64 + bob, 23, true);
    kso_hline(c, 17, 65 + bob, 31, true);
    kso_hline(c, 16, 66 + bob, 33, true);
    kso_hline(c, 17, 67 + bob, 31, true);
    kso_hline(c, 21, 68 + bob, 23, true);
    kso_hline(c, 25, 69 + bob, 15, true);
    if (flare) {
        kso_hline(c, 12, 66 + bob, 4, true);
        kso_hline(c, 49, 66 + bob, 4, true);
    }
    if (surge) {
        kso_vline(c, 32, 60 + bob, 3, true);
        kso_vline(c, 32, 70 + bob, 3, true);
    }
}

static void titan_draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char text[8] = { '0', '0', '0', ' ', 'W', 'P', 'M', '\0' };
    text[0] = (char)('0' + (wpm / 100u) % 10u);
    text[1] = (char)('0' + (wpm / 10u) % 10u);
    text[2] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, 119, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t press_age = s->last_press_ms != 0u
                       ? s->now_ms - s->last_press_ms : UINT32_MAX;
    bool surge = press_age < TITAN_SURGE_MS;
    /* Anticipation: 1 px counter-dip during the first 100 ms of a press. */
    int bob = titan_bob(s->now_ms) + (press_age < 100u ? 1 : 0);
    /* Follow-through: the flare trails 100 ms past the surge window. */
    bool flare = press_age < TITAN_SURGE_MS + 100u;
    int power = titan_power(s);

    titan_sky(c, s->now_ms, 20, 112, 1u, 36u);
    titan_energy_rings(c, s->now_ms, bob);
    titan_draw_shape(c, s->now_ms, bob, false, 2 + power / 40);
    titan_left_eye(c, s, bob, flare);

    /* The bust continues underneath this clip, then meets a crisp horizon. */
    kso_fill_rect(c, 0, TITAN_HORIZON_Y + 1, 64, 14, false);
    kso_hline(c, 0, TITAN_HORIZON_Y, 64, true);
    kso_fill_rect(c, 12, 1, 40, 17, false);
    kso_draw_text_centered(c, 32, 2, "COSMIC", true);
    kso_draw_text_centered(c, 32, 11, "TITAN", true);
    kso_draw_text_centered(c, 32, 120, surge ? "SURGE" : "BREATHING", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t press_age = s->last_press_ms != 0u
                       ? s->now_ms - s->last_press_ms : UINT32_MAX;
    int bob = titan_bob(s->now_ms) + (press_age < 100u ? 1 : 0);
    bool flare = press_age < TITAN_SURGE_MS + 100u;
    int power = titan_power(s);

    titan_sky(c, s->now_ms, 11, 90, 7u, 44u);
    titan_draw_shape(c, s->now_ms, bob, true, 2 + power / 40);
    titan_right_eye(c, s, bob, flare);

    kso_fill_rect(c, 16, 1, 32, 9, false);
    kso_draw_text_centered(c, 32, 2, "TITAN", true);

    /* A clean instrument panel leaves the crown and eye against open stars. */
    kso_fill_rect(c, 0, 91, 64, 37, false);
    kso_hline(c, 4, 91, 56, true);
    kso_draw_text_centered(c, 16, 95, "POWER", true);
    kso_draw_text_centered(c, 48, 95, "LEVEL", true);
    kso_fill_rect(c, 6, 107, 52, 7, false);
    kso_rect(c, 4, 105, 56, 11, true);
    if (power > 0) kso_fill_rect(c, 6, 107, power * 52 / 120, 7, true);
    for (int x = 10; x < 58; x += 4) kso_vline(c, x, 107, 7, false);
    titan_draw_wpm(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
