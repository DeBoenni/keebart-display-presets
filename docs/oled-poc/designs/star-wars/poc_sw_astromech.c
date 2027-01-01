// Animation: events
/*
 * PoC 54 — "Astromech" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: key/status-driven redraws; press age selects discrete roll,
 * blink and beep poses without a free-running animation loop. The ABI has no
 * last-press-side bit, so a tiny previous-counter tracker identifies which
 * half advanced (or the dominant delta when several presses are coalesced).
 * All artwork is original geometric pixel art.
 *
 * Left:  an original 20x28 hemisphere-dome droid on treads rolls toward the
 *        last active half. Its eye follows the dome arc via kso_sin32 and
 *        blinks on presses; a BIP/WRR/PEW bubble pops above the dome.
 * Right: diagnostic panel with a triple-size last-beep word derived from
 *        last_key, five-digit L/R press odometers, and eight demo cell pips
 *        that drain during idle and recharge on typing bursts.
 *
 * Motion: ease-in-out on the droid roll (accelerates from center, decelerates
 * into the target detent, symmetric return). Hero = droid roll on press:
 * anticipation = droid dips 1px for 100ms before rolling out; follow-through
 * = beep bubble settles 100ms after the droid stops. Support = eye lens
 * tracking the dome arc (sine). Texture = starfield (static hash placement).
 * Beep bubble fades via 4x4 Bayer dither over its final 200ms. Roll timing
 * quantized to 100ms multiples (ROLL_OUT 300ms, HOLD 600ms, RETURN 1100ms).
 */
#include "oled_canvas.h"

#define DROID_Y          66
#define DROID_CENTER_X   22
#define DROID_LEFT_X      6
#define DROID_RIGHT_X    38
#define ROLL_OUT_MS     300u
#define ROLL_HOLD_MS    600u
#define ROLL_RETURN_MS 1100u
#define BEEP_MS         700u
#define BLINK_MS         90u
#define CHARGE_MS      1500u
#define CELL_DRAIN_MS 20000u
#define CELL_PIPS         8u
#define ROLL_ANTIC_MS   100u
#define BEEP_FADE_MS    200u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int s = kso_sin32((uint32_t)((t * 16) / 256 + 24)); /* -127..127 */
    return (s + 127) * 256 / 254;
}

/* Bayer-dithered fill: opacity 0..16 simulates gray on the 1-bit panel. */
static void dither_fill(kso_canvas_t *c, int x, int y, int w, int h, int opacity) {
    if (opacity <= 0) return;
    if (opacity >= 16) { kso_fill_rect(c, x, y, w, h, true); return; }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if ((int)BAYER4[((y + j) & 3) * 4 + ((x + i) & 3)] < opacity)
                kso_px(c, x + i, y + j, true);
}

/* Original 20x28 dome droid, row-major MSB-first 1bpp (three bytes/row). */
static const uint8_t DROID_MASK[84] = {
    0x00, 0xF0, 0x00, /* 00 ........####........ */
    0x03, 0x0C, 0x00, /* 01 ......##....##...... */
    0x06, 0x06, 0x00, /* 02 .....##......##..... */
    0x0C, 0x03, 0x00, /* 03 ....##........##.... */
    0x18, 0x01, 0x80, /* 04 ...##..........##... */
    0x30, 0x00, 0xC0, /* 05 ..##............##.. */
    0x20, 0x00, 0x40, /* 06 ..#..............#.. */
    0x60, 0x00, 0x60, /* 07 .##..............##. */
    0x40, 0x00, 0x20, /* 08 .#................#. */
    0x40, 0x00, 0x20, /* 09 .#................#. */
    0x40, 0x00, 0x20, /* 10 .#................#. */
    0xFF, 0xFF, 0xF0, /* 11 #################### */
    0x7F, 0xFF, 0xE0, /* 12 .##################. */
    0x40, 0x00, 0x20, /* 13 .#................#. */
    0x4C, 0x03, 0x20, /* 14 .#..##........##..#. */
    0x4C, 0x03, 0x20, /* 15 .#..##........##..#. */
    0x40, 0x00, 0x20, /* 16 .#................#. */
    0x43, 0xFC, 0x20, /* 17 .#....########....#. */
    0x42, 0x04, 0x20, /* 18 .#....#......#....#. */
    0x42, 0x04, 0x20, /* 19 .#....#......#....#. */
    0x43, 0xFC, 0x20, /* 20 .#....########....#. */
    0x40, 0x00, 0x20, /* 21 .#................#. */
    0x7F, 0xFF, 0xE0, /* 22 .##################. */
    0x3F, 0xFF, 0xC0, /* 23 ..################.. */
    0x20, 0x00, 0x40, /* 24 ..#..............#.. */
    0x20, 0x00, 0x40, /* 25 ..#..............#.. */
    0x20, 0x00, 0x40, /* 26 ..#..............#.. */
    0x3F, 0xFF, 0xC0  /* 27 ..################.. */
};

/* No presses yet means idle, even when both timestamps are zero. */
static uint32_t press_age(const kso_state_t *s) {
    if (s->left_presses == 0u && s->right_presses == 0u) return UINT32_MAX;
    return s->now_ms - s->last_press_ms;
}

static uint32_t key_hash(const char *text) {
    uint32_t h = 2166136261u;
    while (*text) {
        h ^= (unsigned char)*text++;
        h *= 16777619u;
    }
    return h;
}

static const char *beep_for_key(const char *key) {
    if (key[0] == '\0') return "BIP";
    switch (key_hash(key) % 3u) {
        case 0u: return "BIP";
        case 1u: return "WRR";
        default: return "PEW";
    }
}

/* Track counter deltas only to recover the last-side information absent from
 * the ABI. Coalesced changes on both halves use the larger delta as a fallback. */
static bool seek_right(const kso_state_t *s) {
    static uint32_t previous_left;
    static uint32_t previous_right;
    static bool previous_valid;
    static bool right_last;
    uint32_t left = s->left_presses;
    uint32_t right = s->right_presses;

    if (!previous_valid) {
        previous_valid = true;
        if (left == 0u && right == 0u) right_last = false;
        else if (left == right) right_last = (key_hash(s->last_key) & 1u) != 0u;
        else right_last = right > left;
    } else if (left != previous_left || right != previous_right) {
        uint32_t delta_left = left - previous_left;
        uint32_t delta_right = right - previous_right;
        if (delta_left == 0u) right_last = true;
        else if (delta_right == 0u) right_last = false;
        else if (delta_left != delta_right) right_last = delta_right > delta_left;
        else right_last = (key_hash(s->last_key) & 1u) != 0u;
    }

    previous_left = left;
    previous_right = right;
    return right_last;
}

/* Droid horizontal position with eased roll and 100ms anticipation dip.
 * Motion: 100ms anticipation (droid leans 1px opposite the target), then
 * ease-in-out roll to the detent, hold, then ease-in-out return to center. */
static int droid_x(const kso_state_t *s, bool right) {
    int target = right ? DROID_RIGHT_X : DROID_LEFT_X;
    int delta = target - DROID_CENTER_X;
    uint32_t age = press_age(s);
    if (age >= ROLL_RETURN_MS) return DROID_CENTER_X;

    /* Anticipation: first 100ms, lean 1px AWAY from the target. */
    if (age < ROLL_ANTIC_MS) {
        return DROID_CENTER_X - (right ? 1 : -1);
    }

    uint32_t roll_age = age - ROLL_ANTIC_MS;
    if (roll_age < ROLL_OUT_MS) {
        int p = (int)(roll_age * 256u / ROLL_OUT_MS);
        return DROID_CENTER_X + (delta * ease_in_out(p)) / 256;
    }
    if (age < ROLL_HOLD_MS) return target;
    /* Return: ease-in-out back to center over the remaining window. */
    uint32_t ret = age - ROLL_HOLD_MS;
    uint32_t ret_total = ROLL_RETURN_MS - ROLL_HOLD_MS;
    int p = (int)(ret * 256u / ret_total);
    return target - (delta * ease_in_out(p)) / 256;
}

static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u && i > 0);
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* Integer-scaled 5x7 text for the diagnostic beep readout. */
static void draw_scaled_centered(kso_canvas_t *c, int cx, int y,
                                 const char *text, int scale) {
    int x = cx - kso_text_width(text) * scale / 2;
    for (int n = 0; text[n]; n++) {
        unsigned char u = (unsigned char)text[n];
        if (u < 32u || u > 126u) u = '?';
        for (int col = 0; col < 5; col++) {
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x + n * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

/* Fixed hash-placed stars: status changes reseed them, idle frames stay still. */
static void draw_stars(kso_canvas_t *c, uint32_t seed) {
    for (uint32_t i = 0u; i < 14u; i++) {
        uint32_t h = (i + 1u) * 2654435761u + 97u + seed * 37u;
        int x = (int)((h >> 24) & 63u);
        int y = 34 + (int)((h >> 16) % 63u);
        kso_px(c, x, y, true);
        if ((h & 15u) == 0u) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* The lens rides the upper dome arc: phase zero is top, +/-8 are the rims. */
static void draw_eye(kso_canvas_t *c, int x, int y, const kso_state_t *s,
                     bool right) {
    uint32_t age = press_age(s);
    uint32_t total = s->left_presses + s->right_presses;
    int sweep = right ? 5 : -5;
    if (age < ROLL_RETURN_MS) {
        uint32_t phase = age / 50u + total * 3u + (right ? 4u : 28u);
        sweep = kso_sin32(phase) * 6 / 127;
    }

    uint32_t arc = (uint32_t)(sweep + 32);
    int dx = kso_sin32(arc) * 7 / 127;
    int dy = kso_sin32(arc + 8u) * 7 / 127;
    int ex = x + 10 + dx;
    int ey = y + 11 - dy;
    bool blink = age < BLINK_MS;
    if (age < ROLL_RETURN_MS &&
        kso_sin32(age / 70u + total * 5u) < -117) {
        blink = true;
    }

    if (blink) {
        kso_hline(c, ex - 2, ey, 5, true);
        kso_px(c, ex, ey + 1, true);
    } else {
        kso_fill_circle(c, ex, ey, 2, true);
        kso_px(c, ex - 1, ey - 1, false);
    }
}

/* Tread bars and ground dashes advance only during the roll pose. */
static void draw_treads(kso_canvas_t *c, int x, int y,
                        const kso_state_t *s, bool right) {
    uint32_t age = press_age(s);
    bool moving = age < ROLL_RETURN_MS;
    unsigned phase = moving ? (unsigned)((age / 45u) & 3u) : 0u;
    if (!right) phase = (4u - phase) & 3u;
    for (unsigned i = 0u; i < 4u; i++) {
        int tx = x + 3 + (int)((i * 4u + phase) % 14u);
        kso_vline(c, tx, y + 25, 2, true);
    }

    kso_hline(c, 2, 100, 60, true);
    int shift = moving ? (int)((age / 45u) & 7u) : 0;
    if (!right) shift = -shift;
    for (int i = 0; i < 8; i++) {
        kso_hline(c, 3 + i * 8 + shift, 102, 4, true);
    }
}

static void draw_beep(kso_canvas_t *c, int cx, const kso_state_t *s) {
    uint32_t age = press_age(s);
    /* Follow-through: bubble lingers 100ms past BEEP_MS with Bayer fade. */
    if (age >= BEEP_MS + BEEP_FADE_MS) return;
    /* Pop-up: rises 2px in the first 100ms (ease-out), then holds. */
    int rise = age < 100u ? 2 - (ease_out((int)(age * 256u / 100u)) * 2) / 256 : 0;
    int y = 40 - rise;
    /* Bayer fade-out over the final 200ms. */
    int opacity = 16;
    if (age >= BEEP_MS) {
        opacity = 16 - (int)((age - BEEP_MS) * 16u / BEEP_FADE_MS);
    }
    kso_fill_round_rect(c, cx - 11, y, 22, 15, 4, false);
    /* Dithered border during fade, solid otherwise. */
    if (opacity >= 16) {
        kso_round_rect(c, cx - 11, y, 22, 15, 4, true);
        kso_draw_text_centered(c, cx, y + 4, beep_for_key(s->last_key), true);
        kso_line(c, cx - 3, y + 15, cx, y + 23, true);
        kso_line(c, cx + 3, y + 15, cx, y + 23, true);
    } else {
        dither_fill(c, cx - 11, y, 22, 1, opacity);
        dither_fill(c, cx - 11, y + 14, 22, 1, opacity);
        dither_fill(c, cx - 11, y, 1, 15, opacity);
        dither_fill(c, cx + 10, y, 1, 15, opacity);
    }
}

/* Demo cell: one pip drains per 20 s idle; a fresh burst restores charge. */
static unsigned cell_level(const kso_state_t *s) {
    uint32_t age = press_age(s);
    bool any = s->left_presses != 0u || s->right_presses != 0u;
    uint32_t idle_ms = any ? age : s->now_ms;
    unsigned drain = (unsigned)(idle_ms / CELL_DRAIN_MS);
    if (drain > CELL_PIPS) drain = CELL_PIPS;

    unsigned charge = 0u;
    if (age < CHARGE_MS) charge = 2u;
    else if (s->wpm >= 20u) charge = 1u;

    int level = (int)CELL_PIPS - (int)drain + (int)charge;
    if (level < 0) level = 0;
    if (level > (int)CELL_PIPS) level = (int)CELL_PIPS;
    return (unsigned)level;
}

static void draw_cell(kso_canvas_t *c, const kso_state_t *s) {
    unsigned level = cell_level(s);
    kso_draw_text(c, 3, 113, "CELL", true);
    for (unsigned i = 0u; i < CELL_PIPS; i++) {
        int x = 31 + (int)i * 4;
        kso_rect(c, x, 113, 3, 7, true);
        if (i < level) kso_fill_rect(c, x + 1, 114, 1, 5, true);
    }
    bool any = s->left_presses != 0u || s->right_presses != 0u;
    bool charging = any && press_age(s) < CHARGE_MS;
    kso_draw_text_centered(c, 32, 121, charging ? "CHARGING" : "STANDBY", true);
}

/* Five-digit rolling odometer; each row always fits beside its side label. */
static void counter_row(kso_canvas_t *c, int y, const char *label, uint32_t value) {
    char digits[6];
    value %= 100000u;
    digits[0] = (char)('0' + (value / 10000u) % 10u);
    digits[1] = (char)('0' + (value / 1000u) % 10u);
    digits[2] = (char)('0' + (value / 100u) % 10u);
    digits[3] = (char)('0' + (value / 10u) % 10u);
    digits[4] = (char)('0' + value % 10u);
    digits[5] = '\0';
    kso_draw_text(c, 4, y, label, true);
    kso_draw_text(c, 31, y, digits, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool right = seek_right(s);
    bool any = s->left_presses != 0u || s->right_presses != 0u;
    uint32_t age = press_age(s);
    int x = droid_x(s, right);
    int cx = x + 10;

    draw_stars(c, s->layer);
    kso_draw_text_centered(c, 32, 2, "ASTROMECH", true);
    const char *layer = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 4, 56, 13, layer, 0u, true);
    kso_draw_text_centered(c, 32, 25,
                           any ? (right ? "SEEK RIGHT" : "SEEK LEFT") : "DOME READY",
                           true);

    draw_beep(c, cx, s);
    kso_fill_rect(c, x, DROID_Y, 20, 28, false);
    kso_blit_mask(c, x, DROID_Y, 20, 28, DROID_MASK, true);
    draw_eye(c, x, DROID_Y, s, right);
    draw_treads(c, x, DROID_Y, s, right);

    kso_hline(c, 3, 105, 58, true);
    kso_draw_text(c, 3, 110, "WPM", true);
    draw_u32_right(c, 61, 110, s->wpm);
    kso_draw_text_centered(c, 32, 121,
                           any && age < CHARGE_MS ? "LINK ACTIVE" : "DOME IDLE",
                           true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "ASTRO DIAG", true);
    kso_hline(c, 3, 11, 58, true);
    kso_draw_text_centered(c, 32, 15, "LAST BEEP", true);
    draw_scaled_centered(c, 32, 26, beep_for_key(s->last_key), 3);

    kso_draw_text_centered(c, 32, 51, "LAST KEY", true);
    const char *key = s->last_key[0] ? s->last_key : "NONE";
    kso_draw_marquee_centered(c, 4, 56, 61, key, 0u, true);

    kso_hline(c, 3, 70, 58, true);
    kso_draw_text_centered(c, 32, 74, "ODOMETER", true);
    counter_row(c, 87, "L", s->left_presses);
    counter_row(c, 99, "R", s->right_presses);
    kso_hline(c, 3, 109, 58, true);
    draw_cell(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
