// Animation: balanced
/*
 * PoC 209 — "VN Dialogue Box" (OLED 64x128, Sofle Choc Pro).
 *
 * Visual-novel dialogue: a notched window at the bottom of the half with
 * a name plate, typewriter text reveal and a blinking continue cursor.
 * Lines rotate on a slow clock; reveal speed scales with wpm.
 *
 * Left:  window with name plate = layer_name, rotating narrator lines,
 *        scene pips in the header.
 * Right: same window with speaker plate "YOU", text built from last_key,
 *        twinkling header stars and WPM digits; reveal speed scales with wpm.
 */
#include "oled_canvas.h"

#define VN_LINE_MS 6000u
#define VN_ROWS 6
#define VN_COLS 9

static const char *VN_LINES[4] = {
    "the cursor blinks. the board hums. a key waits in the dark.",
    "every press is a small wave on the glass sea of the desk.",
    "the room leans in. your fingers tell it a quiet story.",
    "type on. the night is long and the keeb is warm."
};

/* Window outline with 3 px corner notches. */
static void notched_box(kso_canvas_t *c, int x, int y, int w, int h) {
    int n = 3;
    kso_hline(c, x + n, y, w - 2 * n, true);
    kso_hline(c, x + n, y + h - 1, w - 2 * n, true);
    kso_vline(c, x, y + n, h - 2 * n, true);
    kso_vline(c, x + w - 1, y + n, h - 2 * n, true);
    kso_line(c, x, y + n, x + n, y, true);
    kso_line(c, x + w - 1 - n, y, x + w - 1, y + n, true);
    kso_line(c, x, y + h - 1 - n, x + n, y + h - 1, true);
    kso_line(c, x + w - 1 - n, y + h - 1, x + w - 1, y + h - 1 - n, true);
}

/* Filled name plate with knocked-out text. */
static void name_plate(kso_canvas_t *c, int x, int y, const char *name) {
    int w = kso_text_width(name);
    int pw = w + 8;
    if (pw < 16) pw = 16;
    kso_fill_round_rect(c, x, y, pw, 11, 3, true);
    kso_draw_text(c, x + 4, y + 2, name, false);
}

/* Blinking down-triangle continue cursor. */
static void continue_cursor(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    if (((now_ms / 300u) & 1u) != 0u) return;
    kso_px(c, x, y, true);
    kso_hline(c, x - 1, y + 1, 3, true);
    kso_hline(c, x - 2, y + 2, 5, true);
}

/* Reveal the first `shown` chars of text inside the window, wrapping. */
static void typewriter(kso_canvas_t *c, const char *text, int shown) {
    int i = 0;
    for (const char *p = text; *p; p++, i++) {
        int row = i / VN_COLS;
        if (row >= VN_ROWS || i >= shown) break;
        kso_draw_char(c, 5 + (i % VN_COLS) * 6, 77 + row * 8, *p, true);
    }
}

/* Chars revealed so far on the current line; faster typing = faster reveal. */
static int reveal_count(uint32_t now_ms, uint8_t wpm) {
    int step = 140 - (int)wpm;          /* ms per char */
    if (step < 40) step = 40;
    return (int)((now_ms % VN_LINE_MS) / (uint32_t)step);
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

/* Truncate src into buf (cap chars + NUL). */
static void trunc8(char *buf, const char *src, int cap) {
    int i = 0;
    for (; src[i] && i < cap; i++) buf[i] = src[i];
    buf[i] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idx = (s->now_ms / VN_LINE_MS) % 4u;
    const char *line = VN_LINES[idx];
    int shown = reveal_count(s->now_ms, s->wpm);

    /* header: scene pips */
    kso_draw_text(c, 2, 4, "SCENE", true);
    for (uint32_t i = 0; i < 4u; i++) {
        if (i == idx) kso_fill_rect(c, 36 + (int)i * 6, 4, 4, 4, true);
        else kso_rect(c, 36 + (int)i * 6, 4, 4, 4, true);
    }

    /* name plate = layer name */
    char buf[9];
    trunc8(buf, s->layer_name[0] ? s->layer_name : "NARRATOR", 8);
    name_plate(c, 6, 63, buf);

    notched_box(c, 2, 72, 60, 54);
    typewriter(c, line, shown);
    continue_cursor(c, 56, 119, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int shown = reveal_count(s->now_ms, s->wpm);

    /* header: WPM + twinkling stars */
    kso_draw_text(c, 2, 4, "WPM", true);
    draw_wpm3(c, 26, 4, s->wpm);
    for (int i = 0; i < 3; i++) {
        if (((s->now_ms / 250u + (uint32_t)i * 7u) % 5u) < 2u) {
            int x = 50 + i * 6;
            kso_px(c, x, 5, true);
            kso_px(c, x - 1, 5, true);
            kso_px(c, x + 1, 5, true);
            kso_px(c, x, 4, true);
            kso_px(c, x, 6, true);
        }
    }

    /* speaker plate */
    name_plate(c, 6, 63, "YOU");

    /* text built from last_key */
    char buf[64];
    const char *parts[3];
    parts[0] = "you hit '";
    parts[1] = s->last_key[0] ? s->last_key : "-";
    parts[2] = "' - the room leaned in and the LEDs blinked once.";
    int i = 0;
    for (int p = 0; p < 3; p++) {
        for (const char *q = parts[p]; *q && i < 62; q++) buf[i++] = *q;
    }
    buf[i] = '\0';

    notched_box(c, 2, 72, 60, 54);
    typewriter(c, buf, shown);
    continue_cursor(c, 56, 119, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
