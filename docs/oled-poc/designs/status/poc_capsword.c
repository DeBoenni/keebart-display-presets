// Animation: events
/*
 * PoC 930 — "Caps Word Train" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: a bounded consist records key labels only while Caps Word is
 * active. A changed press counter or last_press_ms adds one car; repeated
 * renders of the same event add nothing. Releasing the lock clears the train,
 * and a full eight-car consist drops its oldest car. No heap or device access.
 *
 * Left:  original geometric locomotive with a 3x "Aa" boiler, inverted while
 *        armed, hash-placed steam-puff masks, wheels, track, and a solid/empty
 *        lock lamp. Right: up to eight coupled key-label cars, the latest
 *        last_key on an inverted caboose, an empty siding when disarmed, and
 *        a small WPM readout.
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

/* Only 84 bytes of writable state: eight short labels and event edge data. */
static struct {
    uint32_t seen_presses;
    uint32_t seen_press_ms;
    char labels[CW_MAX_CARS][CW_LABEL_CAP];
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

static void add_car(const char *key) {
    if (cw.count == CW_MAX_CARS) {
        for (int i = 1; i < CW_MAX_CARS; i++) {
            copy_label(cw.labels[i - 1], cw.labels[i]);
        }
        cw.count--;
    }
    copy_label(cw.labels[cw.count], key);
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
            add_car(s->last_key);
        }
    } else if (!armed) {
        cw.count = 0u;
        cw.armed = 0u;
    } else {
        if (cw.armed == 0u) cw.count = 0u;
        if (new_press) add_car(s->last_key[0] != '\0' ? s->last_key : "?");
        cw.armed = 1u;
    }

    cw.seen_presses = presses;
    cw.seen_press_ms = s->last_press_ms;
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

static void draw_lock_lamp(kso_canvas_t *c, bool armed) {
    kso_fill_circle(c, 32, 106, 5, true);
    if (armed) {
        /* Solid lamp plus four static rays. */
        kso_hline(c, 32, 98, 1, true);
        kso_hline(c, 32, 114, 1, true);
        kso_vline(c, 24, 106, 1, true);
        kso_vline(c, 40, 106, 1, true);
    } else {
        kso_fill_circle(c, 32, 106, 3, false); /* empty center */
    }
    kso_draw_text_centered(c, 32, 115, armed ? "LOCK ON" : "LOCK OFF", true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool armed = (s->locks & KSO_LOCK_CAPS_WORD) != 0u;
    kso_draw_text_centered(c, 32, 1, "CAPS WORD", true);

    if (armed) {
        uint32_t h = (cw.seen_presses * 2654435761u + 97u) >> 24;
        int px = 11 + (int)(h % 4u) * 3;
        int py = 10 + (int)(h & 1u);
        const uint8_t *puff = (cw.seen_presses & 1u) != 0u ? STEAM_B : STEAM_A;
        kso_blit_mask(c, px, py, 8, 6, puff, true);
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
    draw_lock_lamp(c, armed);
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

static void draw_car(kso_canvas_t *c, int i, bool caboose) {
    int y = CW_CAR_Y0 + i * CW_CAR_PITCH;
    if (caboose) {
        kso_fill_rect(c, 25, y - 3, 14, 3, true); /* cupola */
        kso_fill_round_rect(c, CW_CAR_X, y, CW_CAR_W, CW_CAR_H, 2, true);
    } else {
        kso_round_rect(c, CW_CAR_X, y, CW_CAR_W, CW_CAR_H, 2, true);
    }
    kso_draw_text_centered(c, 32, y + 2, cw.labels[i], !caboose);
    kso_fill_circle(c, 10, y + 11, 1, true);
    kso_fill_circle(c, 53, y + 11, 1, true);
    if (i + 1 < (int)cw.count) kso_vline(c, 32, y + 10, 3, true);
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
            draw_car(c, i, i + 1 == (int)cw.count);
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
