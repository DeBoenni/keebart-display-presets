// Animation: balanced
/*
 * PoC 7 — "Layer Elevator" (OLED 64x128, Sofle Choc Pro).
 *
 * The layer stack is an eight-floor elevator shaft. The active layer is a
 * filled cab, neighboring layers are outlined floors, and the cab snaps to
 * the current floor because no previous-layer state is available. A sine-
 * driven travel arrow keeps both halves moving in balanced mode.
 *
 * Left:  numbered shaft with the active cab, travel arrow, and large layer
 *        digits. Right: current-floor indicator beside modifier/lock lamps,
 *        an active-layer name marquee, and an eight-button floor directory.
 */
#include "oled_canvas.h"

#define FLOOR_COUNT 8
#define FLOOR_BASE_MAX 248u
#define ARROW_STEP_MS 50u

/* Keep the active floor near the middle of an eight-floor window. */
static uint8_t floor_base(uint8_t layer) {
    uint8_t base = layer > 3u ? (uint8_t)(layer - 3u) : 0u;
    if (base > FLOOR_BASE_MAX) base = (uint8_t)FLOOR_BASE_MAX;
    return base;
}

/* Format 0..255 without leading zeroes; return the first digit's index. */
static int format_u8(char buf[4], uint8_t value) {
    int i = 3;
    buf[i--] = '\0';
    do {
        buf[i--] = (char)('0' + value % 10u);
        value = (uint8_t)(value / 10u);
    } while (value != 0u);
    return i + 1;
}

static void draw_floor_number(kso_canvas_t *c, int cx, int y,
                              uint8_t value, bool on) {
    char buf[4];
    int start = format_u8(buf, value);
    kso_draw_text_centered(c, cx, y, buf + start, on);
}

/* Scale the crisp 5x7 digits without introducing floating-point math. */
static void draw_scaled_u8(kso_canvas_t *c, int cx, int y,
                           uint8_t value, int scale, bool on) {
    char buf[4];
    int start = format_u8(buf, value);
    int len = 3 - start;
    int x = cx - ((len * 6 - 1) * scale) / 2;

    for (int i = 0; i < len; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)buf[start + i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * scale, y + row * scale,
                                  scale, scale, on);
                }
            }
        }
        x += 6 * scale;
    }
}

/* Vertical travel rail with a deterministic sine-driven position marker. */
static void travel_arrow(kso_canvas_t *c, int x, int top, int bottom,
                         uint32_t now_ms, uint32_t phase) {
    int span = bottom - top - 10;
    int y = top + 5 + ((kso_sin32(now_ms / ARROW_STEP_MS + phase) + 127) * span) / 254;

    kso_vline(c, x, top + 3, bottom - top - 6, true);
    kso_line(c, x, top, x - 2, top + 3, true);
    kso_line(c, x, top, x + 2, top + 3, true);
    kso_line(c, x, bottom, x - 2, bottom - 3, true);
    kso_line(c, x, bottom, x + 2, bottom - 3, true);

    kso_fill_rect(c, x - 2, y - 1, 5, 3, true);
    kso_px(c, x - 3, y, true);
    kso_px(c, x + 3, y, true);
}

static void status_lamp(kso_canvas_t *c, int x, int y,
                        bool active, const char *label) {
    if (active) {
        kso_fill_round_rect(c, x, y, 13, 9, 2, true);
        kso_draw_text_centered(c, x + 6, y + 1, label, false);
    } else {
        kso_round_rect(c, x, y, 13, 9, 2, true);
        kso_draw_text_centered(c, x + 6, y + 1, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t base = floor_base(s->layer);

    kso_draw_text_centered(c, 32, 1, "LAYER LIFT", true);
    kso_rect(c, 14, 11, 36, 76, true);

    /* Highest floor at the top; the active floor is a filled, inverted cab. */
    for (int row = 0; row < FLOOR_COUNT; row++) {
        uint8_t floor_no = (uint8_t)(base + (FLOOR_COUNT - 1 - row));
        int y = 13 + row * 9;
        bool active = floor_no == s->layer;
        if (active) {
            kso_fill_round_rect(c, 17, y, 30, 9, 2, true);
        } else {
            kso_round_rect(c, 17, y, 30, 9, 2, true);
        }
        draw_floor_number(c, 32, y + 1, floor_no, !active);
    }

    travel_arrow(c, 57, 13, 84, s->now_ms, 0u);

    kso_hline(c, 2, 88, 60, true);
    kso_draw_text_centered(c, 32, 90, "CURRENT", true);
    int scale = s->layer < 100u ? 4 : 3;
    draw_scaled_u8(c, 32, 126 - 7 * scale, s->layer, scale, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t base = floor_base(s->layer);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 2, "DIRECTORY", true);

    /* Current-floor cab, with all modifier and lock lamps beside it. */
    kso_fill_round_rect(c, 1, 12, 26, 41, 3, true);
    kso_draw_text_centered(c, 14, 16, "FLR", false);
    int scale = s->layer < 10u ? 3 : (s->layer < 100u ? 2 : 1);
    draw_scaled_u8(c, 14, 36 - (7 * scale) / 2, s->layer, scale, false);
    travel_arrow(c, 30, 15, 49, s->now_ms, 8u);

    status_lamp(c, 35, 14, (s->mods & KSO_MOD_CTRL) != 0, "CT");
    status_lamp(c, 35, 23, (s->mods & KSO_MOD_SHIFT) != 0, "SH");
    status_lamp(c, 35, 32, (s->mods & KSO_MOD_ALT) != 0, "AL");
    status_lamp(c, 35, 41, (s->mods & KSO_MOD_GUI) != 0, "GU");
    status_lamp(c, 50, 14, (s->locks & KSO_LOCK_NUM) != 0, "NU");
    status_lamp(c, 50, 23, (s->locks & KSO_LOCK_CAPS) != 0, "CA");
    status_lamp(c, 50, 32, (s->locks & KSO_LOCK_SCROLL) != 0, "SC");
    status_lamp(c, 50, 41, (s->locks & KSO_LOCK_CAPS_WORD) != 0, "CW");

    kso_draw_text_centered(c, 32, 55, "LAYER NAME", true);
    kso_rect(c, 2, 64, 60, 17, true);
    kso_draw_marquee_centered(c, 4, 56, 69, lname, s->now_ms, true);

    /* Two-column directory for the same eight-floor window as the shaft. */
    kso_draw_text_centered(c, 32, 82, "FLOORS", true);
    for (int i = 0; i < FLOOR_COUNT; i++) {
        uint8_t floor_no = (uint8_t)(base + i);
        int x = (i & 1) == 0 ? 2 : 33;
        int y = 91 + (i / 2) * 9;
        bool active = floor_no == s->layer;
        if (active) {
            kso_fill_round_rect(c, x, y, 29, 9, 2, true);
        } else {
            kso_round_rect(c, x, y, 29, 9, 2, true);
        }
        draw_floor_number(c, x + 14, y + 1, floor_no, !active);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
