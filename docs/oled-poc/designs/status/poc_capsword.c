// Animation: balanced
/*
 * PoC 930 — "Caps Word Train" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a bounded consist records key labels only while Caps Word is
 * active. A changed press counter or last_press_ms adds one car; repeated
 * renders of the same event add nothing. Releasing the lock clears the train,
 * and a full eight-car consist drops its oldest car. No heap or device access.
 *
 * Left:  original geometric locomotive with a 3x "Aa" boiler, inverted while
 *        armed, hash-placed steam-puff masks, wheels, track, and a solid/empty
 *        lock lamp. Right: up to eight coupled key-label cars, the latest
 *        last_key on an inverted caboose, an empty siding when disarmed, and
 *        a small WPM readout.
 *
 * Motion: ease-out family for every entrance; no linear motion (no continuous
 *         loops in this design).
 *         Hero:    the newest car — it slides in from 6 px right on an
 *                  ease-out curve over 300 ms when a press adds it.
 *         Support: the steam puff rises 3 px while Bayer-fading over 400 ms
 *                  (a chuff that trails the car); the lock lamp dips 1 px for
 *                  100 ms (anticipation) before its four rays pop in on a
 *                  100 ms stagger when the lock arms.
 *         Texture: none — the train holds still between presses (restraint).
 *         Follow-through: the coupling link under a new car appears 100 ms
 *                  after the car lands, and the LOCK ON/OFF label settles
 *                  100 ms after the last ray pops, Bayer-fading in.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CW_MAX_CARS 8
#define CW_LABEL_LEN 8
#define CW_LABEL_CAP (CW_LABEL_LEN + 1)
#define CW_CAR_X 5
#define CW_CAR_W 54
#define CW_CAR_H 10
#define CW_CAR_Y0 15
#define CW_CAR_PITCH 13

#define CW_SLIDE_MS   300u   /* newest car entrance */
#define CW_CHUFF_MS   400u   /* steam puff rise + fade */
#define CW_LINK_DELAY 400u   /* coupling appears 100 ms after the 300 ms slide */
#define CW_LAMP_MS    500u   /* label settles after the last staggered ray */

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

/* Sprite blit gated through a Bayer fade level (0..16). */
static void blit_mask_fade(kso_canvas_t *c, int x, int y, int w, int h,
                           const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) {
                int px = x + i;
                int py = y + j;
                if (fade_hit(px, py, level)) kso_px(c, px, py, true);
            }
        }
    }
}

/* Only ~100 bytes of writable state: eight short labels, their landing
 * times, and event edge data. */
static struct {
    uint32_t seen_presses;
    uint32_t seen_press_ms;
    char labels[CW_MAX_CARS][CW_LABEL_CAP];
    uint32_t car_ms[CW_MAX_CARS];
    uint8_t count;
    uint8_t armed;
    uint8_t primed;
} cw;

/* Original 8x6 steam puffs, row-major MSB-first; press parity selects a frame. */
static const uint8_t STEAM_A[6] = {0x18, 0x3C, 0x7E, 0xFF, 0x7E, 0x3C};
static const uint8_t STEAM_B[6] = {0x0C, 0x1E, 0x3F, 0x7F, 0x3F, 0x1E};

static void copy_label(char *dst, const char *src) {
    int i = 0;
    while (i < CW_LABEL_LEN && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void add_car(const char *key, uint32_t now_ms) {
    if (cw.count == CW_MAX_CARS) {
        for (int i = 1; i < CW_MAX_CARS; i++) {
            copy_label(cw.labels[i - 1], cw.labels[i]);
            cw.car_ms[i - 1] = cw.car_ms[i];
        }
        cw.count--;
    }
    copy_label(cw.labels[cw.count], key);
    cw.car_ms[cw.count] = now_ms;
    cw.count++;
}

/* Update once per observed event, not once per half or per repeated frame. */
static void consist_update(const kso_state_t *s) {
    bool armed = (s->locks & KSO_LOCK_CAPS_WORD) != 0u;
    uint32_t presses = s->left_presses + s->right_presses;
    bool new_press = presses != cw.seen_presses ||
                     s->last_press_ms != cw.seen_press_ms;

    if (cw.primed == 0u) {
        cw.primed = 1u;
        cw.count = 0u;
        cw.armed = (uint8_t)armed;
        /* A cold boot already in Caps Word adopts its current key as car one. */
        if (armed && s->last_press_ms != 0u && s->last_key[0] != '\0') {
            add_car(s->last_key, s->now_ms);
        }
    } else if (!armed) {
        cw.count = 0u;
        cw.armed = 0u;
    } else {
        if (cw.armed == 0u) cw.count = 0u;
        if (new_press) add_car(s->last_key[0] != '\0' ? s->last_key : "?", s->now_ms);
        cw.armed = 1u;
    }

    cw.seen_presses = presses;
    cw.seen_press_ms = s->last_press_ms;
}

/* Wrap-safe press age; false when the timestamp is unknown or in the future. */
static bool press_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

/* One 5x7 glyph at 3x scale; every set font pixel becomes a 3x3 block. */
static void scaled_glyph(kso_canvas_t *c, int x, int y, char ch, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if ((cols[col] & (uint8_t)(1u << row)) != 0u) {
                kso_fill_rect(c, x + col * 3, y + row * 3, 3, 3, on);
            }
        }
    }
}

static void draw_loco_letters(kso_canvas_t *c, bool inverted) {
    /* Two glyphs at 3x occupy 33x21 pixels, centered in the 64px half. */
    scaled_glyph(c, 15, 38, 'A', !inverted);
    scaled_glyph(c, 33, 38, 'a', !inverted);
}

static void draw_track_left(kso_canvas_t *c) {
    for (int x = 2; x < 64; x += 8) kso_vline(c, x, 90, 9, true);
    kso_hline(c, 0, 92, 64, true);
    kso_hline(c, 0, 96, 64, true);
}

/* Lock lamp clock: tracks arming edges for the anticipation dip, the
 * staggered ray pop-in, and the follow-through label settle. */
static struct {
    uint8_t armed;
    uint8_t prev;
    uint32_t ms;
    uint8_t primed;
} lamp;

static void draw_lock_lamp(kso_canvas_t *c, const kso_state_t *s, bool armed) {
    if (lamp.primed == 0u) {
        lamp.armed = (uint8_t)armed;
        lamp.prev = (uint8_t)armed;
        lamp.ms = s->now_ms;
        lamp.primed = 1u;
    } else if (lamp.armed != (uint8_t)armed) {
        lamp.prev = lamp.armed;
        lamp.armed = (uint8_t)armed;
        lamp.ms = s->now_ms;
    }
    uint32_t age = s->now_ms - lamp.ms;
    bool label_armed = age >= CW_LAMP_MS ? armed : (lamp.prev != 0u);

    /* Anticipation: the lamp dips to r=4 for 100 ms before the rays pop. */
    int r = (armed && age < 100u) ? 4 : 5;
    kso_fill_circle(c, 32, 106, r, true);
    if (armed) {
        /* Four rays pop in on a 100 ms stagger (400 ms total, under cap). */
        if (age >= 100u) kso_hline(c, 32, 98, 1, true);
        if (age >= 200u) kso_hline(c, 32, 114, 1, true);
        if (age >= 300u) kso_vline(c, 24, 106, 1, true);
        if (age >= 400u) kso_vline(c, 40, 106, 1, true);
    } else {
        kso_fill_circle(c, 32, 106, 3, false); /* empty center */
    }
    /* Follow-through: the label settles 100 ms after the last ray, fading. */
    const char *text = label_armed ? "LOCK ON" : "LOCK OFF";
    if (age >= CW_LAMP_MS) {
        uint32_t t = age - CW_LAMP_MS;
        if (t > 200u) t = 200u;
        int p = ease_out((int)(t * 256u / 200u));
        draw_text_fade_centered(c, 32, 115, text, (p * 16) / 256);
    } else {
        kso_draw_text_centered(c, 32, 115, text, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool armed = (s->locks & KSO_LOCK_CAPS_WORD) != 0u;
    kso_draw_text_centered(c, 32, 1, "CAPS WORD", true);

    /* Steam chuff: the puff rises 3 px on an ease-out while Bayer-fading
     * over 400 ms — support motion that trails the newest car (hero). */
    uint32_t age = 0u;
    if (armed && press_age(s, &age) && age < CW_CHUFF_MS) {
        uint32_t h = (cw.seen_presses * 2654435761u + 97u) >> 24;
        int px = 11 + (int)(h % 4u) * 3;
        int rise = (ease_out((int)(age * 256u / CW_CHUFF_MS)) * 3) / 256;
        int py = 10 + (int)(h & 1u) - rise;
        int level;
        if (age < 100u) level = (int)(age * 16u / 100u);
        else level = 16 - (int)((age - 100u) * 16u / (CW_CHUFF_MS - 100u));
        const uint8_t *puff = (cw.seen_presses & 1u) != 0u ? STEAM_B : STEAM_A;
        blit_mask_fade(c, px, py, 8, 6, puff, level);
    }

    /* Chimney, dome, boiler, and an original geometric cowcatcher. */
    kso_fill_rect(c, 11, 18, 13, 3, true);
    kso_fill_rect(c, 14, 21, 7, 9, true);
    kso_fill_round_rect(c, 40, 23, 10, 7, 3, true);
    if (armed) kso_fill_round_rect(c, 5, 29, 54, 45, 6, true);
    else kso_round_rect(c, 5, 29, 54, 45, 6, true);
    draw_loco_letters(c, armed);
    kso_hline(c, 12, 65, 40, !armed);

    kso_line(c, 5, 61, 0, 83, true);
    kso_line(c, 5, 68, 4, 83, true);
    kso_line(c, 5, 75, 8, 83, true);
    kso_hline(c, 0, 83, 10, true);

    for (int x = 20; x <= 46; x += 26) {
        kso_fill_circle(c, x, 81, 7, true);
        kso_fill_circle(c, x, 81, 3, false);
        kso_fill_circle(c, x, 81, 1, true);
    }
    draw_track_left(c);
    draw_lock_lamp(c, s, armed);
}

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

static void draw_track_right(kso_canvas_t *c) {
    kso_vline(c, 2, 12, 107, true);
    kso_vline(c, 61, 12, 107, true);
    for (int y = 15; y <= 118; y += CW_CAR_PITCH) {
        kso_hline(c, 0, y, 5, true);
        kso_hline(c, 59, y, 5, true);
    }
}

static void draw_empty_siding(kso_canvas_t *c, bool armed) {
    kso_round_rect(c, CW_CAR_X, 20, CW_CAR_W, 18, 4, true);
    kso_draw_text_centered(c, 32, 25, armed ? "READY" : "EMPTY", true);

    /* Buffer stop at the end of the empty siding. */
    kso_hline(c, 8, 45, 48, true);
    kso_vline(c, 12, 40, 11, true);
    kso_vline(c, 51, 40, 11, true);
    kso_draw_text_centered(c, 32, 60, armed ? "PRESS KEY" : "LOCK OFF", true);
    kso_draw_text_centered(c, 32, 72, armed ? "ADDS A CAR" : "CLEARED", true);
}

/* One car, shifted right by dx px during its eased entrance. The coupling
 * below only draws once the newer car below has landed (follow-through). */
static void draw_car(kso_canvas_t *c, int i, bool caboose, int dx, bool coupled) {
    int y = CW_CAR_Y0 + i * CW_CAR_PITCH;
    if (caboose) {
        kso_fill_rect(c, 25 + dx, y - 3, 14, 3, true); /* cupola */
        kso_fill_round_rect(c, CW_CAR_X + dx, y, CW_CAR_W, CW_CAR_H, 2, true);
    } else {
        kso_round_rect(c, CW_CAR_X + dx, y, CW_CAR_W, CW_CAR_H, 2, true);
    }
    kso_draw_text_centered(c, 32 + dx, y + 2, cw.labels[i], !caboose);
    kso_fill_circle(c, 10 + dx, y + 11, 1, true);
    kso_fill_circle(c, 53 + dx, y + 11, 1, true);
    if (coupled) kso_vline(c, 32 + dx, y + 10, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bool armed = (s->locks & KSO_LOCK_CAPS_WORD) != 0u;
    char count[4] = {(char)('0' + cw.count), '/', '8', '\0'};
    kso_draw_text(c, 2, 1, "CARS", true);
    kso_draw_text(c, 44, 1, count, true);
    kso_hline(c, 2, 10, 60, true);
    draw_track_right(c);

    if (cw.count == 0u) {
        draw_empty_siding(c, armed);
    } else {
        for (int i = 0; i < (int)cw.count; i++) {
            bool caboose = i + 1 == (int)cw.count;
            /* Hero: the newest car slides in from 6 px right, ease-out. */
            int dx = 0;
            if (caboose) {
                uint32_t age = s->now_ms - cw.car_ms[i];
                if (age < CW_SLIDE_MS) {
                    int p = ease_out((int)(age * 256u / CW_SLIDE_MS));
                    dx = ((256 - p) * 6) / 256;
                }
            }
            /* Follow-through: the coupling appears 100 ms after the car
             * below has landed (300 ms slide + 100 ms). */
            bool coupled = false;
            if (i + 1 < (int)cw.count) {
                uint32_t below_age = s->now_ms - cw.car_ms[i + 1];
                coupled = below_age >= CW_LINK_DELAY;
            }
            draw_car(c, i, caboose, dx, coupled);
        }
    }

    kso_hline(c, 2, 119, 60, true);
    kso_draw_text(c, 2, 121, "WPM", true);
    draw_u32_right(c, 62, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    consist_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
