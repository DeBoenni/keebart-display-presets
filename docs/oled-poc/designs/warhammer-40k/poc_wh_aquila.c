// Animation: events
/*
 * PoC 54 — "Imperial Aquila" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: key/status redraws sample the state; there is no private timer,
 * stored animation state, or idle redraw requirement. A press within 1.2 s at
 * 8+ WPM raises the wings for that frame; a later redraw returns them to rest.
 * All artwork is an original geometric heraldic arrangement.
 *
 * Left:  a roughly 52-pixel double-headed eagle, mirrored from one wing mask,
 *        with notched feathers, a central skull and a layered tail. A typing
 *        burst rotates both wings up one notch and adds an expanded flash
 *        outline. The current layer name sits inverted on a ribbon below.
 * Right: a rounded shoulder pad with an original skull-and-bolt chapter sigil.
 *        Left/right presses become kill tallies in groups of five (25 marks
 *        maximum, then a + overflow mark), and WPM is labelled GLORY.
 */
#include "oled_canvas.h"

#define AQUILA_BURST_MS 1200u
#define AQUILA_TALLY_MAX 25u

/* Original 16x16 skull mask, row-major and MSB-first. */
static const uint8_t AQUILA_SKULL[16][2] = {
    {0x07, 0xE0}, /* .....######..... */
    {0x1F, 0xF8}, /* ...##########... */
    {0x3F, 0xFC}, /* ..############.. */
    {0x7F, 0xFE}, /* .##############. */
    {0x7F, 0xFE}, /* .##############. */
    {0x73, 0xCE}, /* .###..####..###. */
    {0x61, 0x86}, /* .##....##....##. */
    {0x61, 0x86}, /* .##....##....##. */
    {0x73, 0xCE}, /* .###..####..###. */
    {0x7E, 0x7E}, /* .######..######. */
    {0x7F, 0xFE}, /* .##############. */
    {0x3F, 0xFC}, /* ..############.. */
    {0x36, 0x6C}, /* ..##.##..##.##.. */
    {0x3F, 0xFC}, /* ..############.. */
    {0x1F, 0xF8}, /* ...##########... */
    {0x0D, 0xB0}, /* ....##.##.##.... */
};

/* Original 29x42 right-wing masks, row-major and MSB-first. Tapered slots
 * separate the feathers; the raised pose has a detached two-pixel flash ring.
 * Both poses share a root and origin so the burst reads as one upward notch.
 */
#define WING_W 29
#define WING_H 42
#define WING_Y 14

static const uint8_t WING_REST[WING_H][4] = {
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x7F, 0xC0},
    {0x00, 0x03, 0xFF, 0x80},
    {0x00, 0x0F, 0xFF, 0x80},
    {0x00, 0x7F, 0xC7, 0x80},
    {0x01, 0xFD, 0xE0, 0x00},
    {0x03, 0xFE, 0x78, 0x00},
    {0x07, 0xDE, 0x3C, 0x00},
    {0x0F, 0xCF, 0x1E, 0x00},
    {0x1D, 0xE7, 0x8E, 0x00},
    {0x3D, 0xE7, 0xC6, 0x00},
    {0x7C, 0xF3, 0xE0, 0x00},
    {0x4E, 0x79, 0xF0, 0x00},
    {0x6E, 0x78, 0xF8, 0x00},
    {0x6F, 0x3C, 0xF8, 0x00},
    {0x67, 0x3C, 0x70, 0x00},
    {0x67, 0x1E, 0x30, 0x00},
    {0x77, 0x9E, 0x00, 0x00},
    {0x73, 0x8F, 0x00, 0x00},
    {0x73, 0xCF, 0x80, 0x00},
    {0x73, 0xC7, 0x00, 0x00},
    {0x71, 0xC6, 0x00, 0x00},
    {0x79, 0xE0, 0x00, 0x00},
    {0x79, 0xE0, 0x00, 0x00},
    {0x78, 0xF0, 0x00, 0x00},
    {0x78, 0xC0, 0x00, 0x00},
    {0x08, 0x00, 0x00, 0x00},
};

static const uint8_t WING_FLARE[WING_H][4] = {
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x03, 0x80},
    {0x00, 0x00, 0x1F, 0x80},
    {0x00, 0x00, 0x3F, 0x00},
    {0x00, 0x00, 0xFF, 0x00},
    {0x00, 0x03, 0xC7, 0x00},
    {0x00, 0x07, 0xE0, 0x00},
    {0x00, 0x0F, 0xF0, 0x00},
    {0x00, 0x1F, 0xF8, 0x00},
    {0x00, 0x39, 0xFE, 0x00},
    {0x00, 0x7C, 0x7C, 0x00},
    {0x00, 0xFE, 0x3C, 0x00},
    {0x00, 0xFF, 0x0C, 0x00},
    {0x01, 0xDF, 0x80, 0x00},
    {0x03, 0xCF, 0xC0, 0x00},
    {0x07, 0xE7, 0xE0, 0x00},
    {0x07, 0xF3, 0xF0, 0x00},
    {0x0E, 0xF1, 0xF0, 0x00},
    {0x0E, 0x78, 0xE0, 0x00},
    {0x0E, 0x7C, 0x40, 0x00},
    {0x1F, 0x3C, 0x00, 0x00},
    {0x1F, 0x1E, 0x00, 0x00},
    {0x17, 0x9F, 0x00, 0x00},
    {0x37, 0x8F, 0x00, 0x00},
    {0x33, 0xCE, 0x00, 0x00},
    {0x33, 0xC6, 0x00, 0x00},
    {0x7B, 0xE0, 0x00, 0x00},
    {0x79, 0xE0, 0x00, 0x00},
    {0x19, 0xF0, 0x00, 0x00},
    {0x18, 0xF0, 0x00, 0x00},
    {0x1C, 0xE0, 0x00, 0x00},
    {0x1C, 0x40, 0x00, 0x00},
    {0x1C, 0x00, 0x00, 0x00},
    {0x0C, 0x00, 0x00, 0x00},
    {0x0E, 0x00, 0x00, 0x00},
    {0x4C, 0x00, 0x00, 0x00},
    {0x48, 0x00, 0x00, 0x00},
    {0x40, 0x00, 0x00, 0x00},
    {0x40, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00},
};

static const uint8_t WING_FLASH[WING_H][4] = {
    {0x00, 0x00, 0x03, 0x80},
    {0x00, 0x00, 0x1C, 0x40},
    {0x00, 0x00, 0x20, 0x20},
    {0x00, 0x00, 0xC0, 0x20},
    {0x00, 0x03, 0x00, 0x40},
    {0x00, 0x04, 0x00, 0x40},
    {0x00, 0x08, 0x00, 0x40},
    {0x00, 0x10, 0x00, 0x80},
    {0x00, 0x20, 0x00, 0x80},
    {0x00, 0x40, 0x00, 0x80},
    {0x00, 0x80, 0x00, 0x80},
    {0x01, 0x00, 0x01, 0x00},
    {0x02, 0x00, 0x01, 0x00},
    {0x02, 0x00, 0x01, 0x00},
    {0x04, 0x00, 0x02, 0x00},
    {0x08, 0x00, 0x02, 0x00},
    {0x10, 0x00, 0x02, 0x00},
    {0x10, 0x00, 0x04, 0x00},
    {0x20, 0x00, 0x04, 0x00},
    {0x20, 0x00, 0x08, 0x00},
    {0x20, 0x00, 0x10, 0x00},
    {0x40, 0x00, 0x10, 0x00},
    {0x40, 0x00, 0x20, 0x00},
    {0x40, 0x00, 0x20, 0x00},
    {0x80, 0x00, 0x40, 0x00},
    {0x80, 0x00, 0x80, 0x00},
    {0x80, 0x00, 0x80, 0x00},
    {0x00, 0x01, 0x00, 0x00},
    {0x00, 0x02, 0x00, 0x00},
    {0x00, 0x02, 0x00, 0x00},
    {0x00, 0x04, 0x00, 0x00},
    {0x00, 0x08, 0x00, 0x00},
    {0x00, 0x10, 0x00, 0x00},
    {0x00, 0x20, 0x00, 0x00},
    {0x00, 0x40, 0x00, 0x00},
    {0x00, 0x80, 0x00, 0x00},
    {0x01, 0x00, 0x00, 0x00},
    {0x02, 0x00, 0x00, 0x00},
    {0x04, 0x00, 0x00, 0x00},
    {0x08, 0x00, 0x00, 0x00},
    {0x90, 0x00, 0x00, 0x00},
    {0x60, 0x00, 0x00, 0x00},
};

static bool typing_burst(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms; /* unsigned: wrap-safe */
    bool has_presses = s->left_presses != 0u || s->right_presses != 0u;
    return has_presses && s->last_press_ms != 0u &&
           s->wpm >= 8u && age < AQUILA_BURST_MS;
}

/* Blit the defined right wing, then reflect those same bits across column 32. */
static void draw_wing_pair(kso_canvas_t *c, const uint8_t rows[WING_H][4]) {
    kso_blit_mask(c, 33, WING_Y, WING_W, WING_H, rows[0], true);
    for (int y = 0; y < WING_H; y++) {
        for (int x = 0; x < WING_W; x++) {
            if ((rows[y][x >> 3] & (uint8_t)(0x80u >> (x & 7))) != 0) {
                kso_px(c, 31 - x, WING_Y + y, true);
            }
        }
    }
}

/* One outward-facing head; side=-1 faces left and side=+1 faces right. */
static void draw_head(kso_canvas_t *c, int side) {
    int cx = 32 + side * 5;
    kso_fill_circle(c, cx, 27, 4, true);
    kso_line(c, cx + side * 3, 25, cx + side * 9, 27, true);
    kso_line(c, cx + side * 9, 27, cx + side * 3, 29, true);
    kso_line(c, cx + side * 3, 25, cx + side * 3, 29, true);
    kso_fill_rect(c, cx + side * 2 - 1, 25, 2, 2, false);

    /* Three angular crown feathers and a two-line neck. */
    kso_line(c, cx - 2, 23, cx - 3, 20, true);
    kso_line(c, cx, 23, cx, 19, true);
    kso_line(c, cx + 2, 23, cx + 3, 20, true);
    kso_line(c, cx - side * 2, 30, 32 + side * 2, 42, true);
    kso_line(c, cx + side * 2, 30, 32 + side * 5, 41, true);
}

static void draw_body_and_tail(kso_canvas_t *c) {
    kso_line(c, 28, 38, 26, 46, true);
    kso_line(c, 36, 38, 38, 46, true);
    kso_line(c, 26, 46, 28, 62, true);
    kso_line(c, 38, 46, 36, 62, true);

    /* Clear a backing so the mask's eye and tooth holes stay dark. */
    kso_fill_circle(c, 32, 52, 10, false);
    kso_fill_rect(c, 25, 52, 15, 12, false);
    kso_blit_mask(c, 24, 45, 16, 16, AQUILA_SKULL[0], true);

    /* Five stacked V feathers make an original geometric tail. */
    for (int i = 0; i < 5; i++) {
        int y = 64 + i * 5;
        int half = 7 - i;
        kso_line(c, 32 - half, y, 32, y + 4, true);
        kso_line(c, 32, y + 4, 32 + half, y, true);
        if (i < 4) kso_vline(c, 32, y + 4, 2, true);
    }
}

static void draw_banner(kso_canvas_t *c, const kso_state_t *s) {
    const char *name = s->layer_name[0] != '\0' ? s->layer_name : "BASE";

    /* Swallow-tailed ribbon ends, notched symmetrically at their outer edges. */
    kso_fill_rect(c, 1, 100, 6, 12, true);
    kso_fill_rect(c, 57, 100, 6, 12, true);
    for (int y = 100; y < 112; y++) {
        int d = y - 106;
        if (d < 0) d = -d;
        int cut = 5 - d;
        if (cut > 0) {
            kso_hline(c, 1, y, cut, false);
            kso_hline(c, 63 - cut, y, cut, false);
        }
    }

    kso_fill_rect(c, 6, 96, 52, 16, true);
    kso_px(c, 6, 96, false);
    kso_px(c, 57, 96, false);
    kso_px(c, 6, 111, false);
    kso_px(c, 57, 111, false);
    kso_vline(c, 7, 100, 8, false);
    kso_vline(c, 56, 100, 8, false);

    /* Elapsed zero keeps long names stationary in events mode and clips them. */
    kso_draw_marquee_centered(c, 9, 46, 100, name, 0u, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool flare = typing_burst(s);

    kso_draw_text_centered(c, 32, 2, "AQUILA", true);
    kso_hline(c, 12, 11, 40, true);
    kso_px(c, 32, 10, true);
    kso_px(c, 32, 12, true);

    if (flare) draw_wing_pair(c, WING_FLASH);
    draw_wing_pair(c, flare ? WING_FLARE : WING_REST);
    for (int side = -1; side <= 1; side += 2) draw_head(c, side);
    draw_body_and_tail(c);
    draw_banner(c, s);
    kso_draw_text_centered(c, 32, 119, "IMPERIAL", true);
}

/* Decimal conversion into an 11-byte buffer; returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t value) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    return buf + i;
}

static void draw_shoulder_pad(kso_canvas_t *c) {
    kso_fill_round_rect(c, 5, 2, 54, 58, 12, true);
    kso_fill_round_rect(c, 8, 5, 48, 52, 9, false);
    kso_round_rect(c, 11, 8, 42, 46, 7, true);

    /* Four inset rivets and a three-notch chapter crown. */
    kso_fill_rect(c, 13, 11, 2, 2, true);
    kso_fill_rect(c, 49, 11, 2, 2, true);
    kso_fill_rect(c, 13, 49, 2, 2, true);
    kso_fill_rect(c, 49, 49, 2, 2, true);
    for (int i = -1; i <= 1; i++) {
        int x = 32 + i * 7;
        kso_line(c, x - 2, 13, x, 10, true);
        kso_line(c, x, 10, x + 2, 13, true);
    }
}

static void draw_chapter_sigil(kso_canvas_t *c) {
    /* An original angular bolt, drawn behind the skull. */
    kso_line(c, 39, 15, 30, 30, true);
    kso_line(c, 40, 16, 31, 31, true);
    kso_line(c, 30, 30, 38, 30, true);
    kso_line(c, 38, 30, 26, 49, true);
    kso_line(c, 37, 31, 25, 50, true);
    kso_line(c, 25, 50, 31, 40, true);

    kso_fill_circle(c, 32, 33, 10, false);
    kso_fill_rect(c, 25, 33, 15, 12, false);
    kso_blit_mask(c, 24, 26, 16, 16, AQUILA_SKULL[0], true);
}

/* Four upright strokes plus a diagonal fifth; at most five groups are shown. */
static void draw_tally_row(kso_canvas_t *c, int y, const char *label, uint32_t value) {
    uint32_t shown = value > AQUILA_TALLY_MAX ? AQUILA_TALLY_MAX : value;
    kso_draw_text(c, 1, y + 1, label, true);
    if (shown == 0u) {
        kso_hline(c, 9, y + 4, 5, true);
        return;
    }
    for (uint32_t i = 0u; i < shown; i++) {
        uint32_t group = i / 5u;
        uint32_t pos = i % 5u;
        int x = 9 + (int)group * 10;
        if (pos < 4u) {
            kso_vline(c, x + (int)pos * 2, y, 9, true);
        } else {
            kso_line(c, x - 1, y + 7, x + 7, y + 1, true);
        }
    }
    if (value > AQUILA_TALLY_MAX) kso_draw_text(c, 59, y + 1, "+", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char num[11];
    const char *wpm_text;

    draw_shoulder_pad(c);
    draw_chapter_sigil(c);

    kso_draw_text_centered(c, 32, 64, "KILL TALLY", true);
    draw_tally_row(c, 77, "L", s->left_presses);
    draw_tally_row(c, 91, "R", s->right_presses);

    kso_hline(c, 7, 105, 50, true);
    kso_draw_text(c, 2, 114, "GLORY", true);
    wpm_text = fmt_u32(num, s->wpm);
    kso_draw_text(c, 62 - kso_text_width(wpm_text), 114, wpm_text, true);
    kso_hline(c, 12, 125, 40, true);
    kso_px(c, 32, 124, true);
    kso_px(c, 32, 126, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
