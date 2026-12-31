// Animation: events
/*
 * PoC 225 — "Blade Temper" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: a key or status change repaints the panel; no frame reads
 * now_ms and no animation state is retained. The press total chooses the
 * latest bright temper mark, so every press advances it along the edge.
 * All artwork is original geometric pixel art inspired by desert blades.
 *
 * Left:  a long, bowed diagonal blade with a cleared fuller, hashed edge
 *        glints, a small angular guard, and the latest temper spark. Low
 *        layer bits and the four modifier bits are cut into the grip as
 *        separate rows of handle notches.
 * Right: a twelve-slot temper ledger beside a small hilt schematic. The
 *        hilt repeats the modifier and layer notches; lock pins, WPM heat
 *        pips, and bounded layer/last-key captions complete the status panel.
 */
#include "oled_canvas.h"

#define BLADE_TIP_Y       23
#define BLADE_BASE_Y      92
#define BLADE_SPAN        (BLADE_BASE_Y - BLADE_TIP_Y)
#define BLADE_BASE_X      16
#define BLADE_TIP_X       52
#define HANDLE_TOP        96
#define HANDLE_BOTTOM     119
#define TEMPER_SLOTS      12u
#define LAYER_NOTCHES     4u
#define HEAT_PIPS         6u

static const uint8_t MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_LETTERS[4][2] = { "C", "S", "A", "G" };
static const uint8_t LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};
static const char LOCK_LETTERS[4][2] = { "N", "C", "S", "W" };

/* Original 5x5 temper spark, row-major MSB-first 1bpp (high five bits). */
static const uint8_t TEMPER_SPARK[5] = {
    0x20, /* ..#.. */
    0x70, /* .###. */
    0xF8, /* ##### */
    0x70, /* .###. */
    0x20  /* ..#.. */
};

/* Cheap deterministic hash for glints and other fixed pseudo-random placement. */
static uint8_t hash8(uint32_t n) {
    return (uint8_t)((n * 2654435761u + 97u) >> 24);
}

static uint32_t press_total(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Slot zero is the first mark; subsequent presses walk toward the tip. */
static unsigned latest_slot(uint32_t total) {
    return total == 0u ? 0u : (unsigned)((total - 1u) % TEMPER_SLOTS);
}

/* Unsigned decimal into an 11-byte buffer; returns the first digit. */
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

/* The centerline is a straight diagonal plus a half-sine bow. */
static int blade_center(int y) {
    if (y <= BLADE_TIP_Y) return BLADE_TIP_X;
    if (y >= BLADE_BASE_Y) return BLADE_BASE_X;
    int from_base = BLADE_BASE_Y - y;
    int phase = from_base * 16 / BLADE_SPAN;
    int linear = BLADE_BASE_X +
                 from_base * (BLADE_TIP_X - BLADE_BASE_X) / BLADE_SPAN;
    return linear + kso_sin32((uint32_t)phase) * 4 / 127;
}

static int blade_half_width(int y) {
    if (y <= BLADE_TIP_Y) return 0;
    if (y >= BLADE_BASE_Y) return 6;
    return 1 + (y - BLADE_TIP_Y) * 5 / BLADE_SPAN;
}

/* Solid silhouette first; the cleared, curved fuller is a second pass. */
static void draw_blade(kso_canvas_t *c) {
    for (int y = BLADE_TIP_Y; y <= BLADE_BASE_Y; y++) {
        int cx = blade_center(y);
        int half = blade_half_width(y);
        kso_hline(c, cx - half, y, half * 2 + 1, true);
    }
    for (int y = BLADE_TIP_Y + 10; y <= BLADE_BASE_Y - 6; y++) {
        int half = blade_half_width(y);
        if (half >= 2) {
            int cx = blade_center(y);
            kso_hline(c, cx - 1, y, 2, false);
            if ((y & 3) == 0) kso_px(c, cx + 2, y, false);
        }
    }
}

/* A few deterministic points sit just outside the cutting edge. */
static void draw_edge_glints(kso_canvas_t *c, uint32_t total) {
    for (unsigned i = 0u; i < 8u; i++) {
        int y = 34 + (int)i * 7;
        int x = blade_center(y) + blade_half_width(y);
        uint8_t h = hash8((uint32_t)i * 37u + total * 11u + 5u);
        if ((h & 3u) == 0u) {
            kso_px(c, x + 1, y, true);
            if ((h & 4u) != 0u) kso_px(c, x + 2, y - 1, true);
        }
    }
}

/* Clear a small socket, then lay a bright original spark over the edge. */
static void draw_latest_temper(kso_canvas_t *c, uint32_t total) {
    unsigned slot = latest_slot(total);
    int y = 82 - (int)slot * 4;
    int x = blade_center(y) + blade_half_width(y) + 1;
    if (total == 0u) {
        kso_rect(c, x - 1, y - 1, 3, 3, true);
        return;
    }
    kso_fill_rect(c, x - 2, y - 2, 5, 5, false);
    kso_blit_mask(c, x - 2, y - 2, 5, 5, TEMPER_SPARK, true);
    kso_px(c, x + 3, y, true);
    kso_px(c, x, y - 3, true);
}

static int handle_x(int y) {
    return BLADE_BASE_X - (y - HANDLE_TOP) * 7 / (HANDLE_BOTTOM - HANDLE_TOP);
}

/* A square socket is dark when off and fully bright when on. */
static void draw_notch(kso_canvas_t *c, int x, int y, bool on) {
    kso_rect(c, x, y, 4, 4, true);
    kso_fill_rect(c, x + 1, y + 1, 2, 2, on);
}

/* The grip carries layer sockets on one rail and modifier sockets on the other. */
static void draw_left_handle(kso_canvas_t *c, const kso_state_t *s) {
    /* Small geometric guard with two swept, angular tabs. */
    kso_line(c, 7, 96, 25, 92, true);
    kso_line(c, 8, 98, 26, 94, true);
    kso_fill_rect(c, 13, 93, 7, 5, true);
    kso_px(c, 6, 95, true);
    kso_px(c, 27, 93, true);

    for (int y = HANDLE_TOP + 1; y <= HANDLE_BOTTOM; y++) {
        int x = handle_x(y);
        kso_hline(c, x - 2, y, 5, true);
    }
    for (int y = 101; y <= 116; y += 5) {
        int x = handle_x(y);
        kso_hline(c, x - 1, y, 3, false);
    }
    kso_hline(c, 6, 120, 9, true);

    for (unsigned i = 0u; i < LAYER_NOTCHES; i++) {
        int y = 98 + (int)i * 6;
        int hx = handle_x(y);
        kso_fill_rect(c, hx - 2, y + 1, 2, 2, false);
        draw_notch(c, hx - 6, y, (s->layer & (1u << i)) != 0u);
    }
    for (unsigned i = 0u; i < 4u; i++) {
        int y = 100 + (int)i * 5;
        int hx = handle_x(y);
        kso_fill_rect(c, hx + 1, y + 1, 2, 2, false);
        draw_notch(c, hx + 3, y, (s->mods & MOD_BITS[i]) != 0u);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    kso_draw_text_centered(c, 32, 2, "BLADE", true);
    kso_draw_text_centered(c, 32, 11, "TEMPER", true);
    kso_hline(c, 4, 20, 56, true);

    draw_blade(c);
    draw_edge_glints(c, total);
    draw_latest_temper(c, total);
    draw_left_handle(c, s);

    kso_draw_text(c, 2, 121, "SAND", true);
    draw_u32_right(c, 62, 121, (uint32_t)latest_slot(total) + 1u);
}

/* Two columns of six ledger cells; the newest earned cell gets a bright rim. */
static void draw_ledger(kso_canvas_t *c, uint32_t total) {
    unsigned filled = total >= TEMPER_SLOTS ? TEMPER_SLOTS : (unsigned)total;
    unsigned latest = latest_slot(total);
    kso_rect(c, 2, 24, 34, 50, true);
    kso_draw_text_centered(c, 19, 27, "MARKS", true);
    for (unsigned i = 0u; i < TEMPER_SLOTS; i++) {
        int x = 5 + (int)(i % 2u) * 15;
        int y = 36 + (int)(i / 2u) * 6;
        if (i < filled) kso_fill_rect(c, x, y, 5, 3, true);
        else kso_rect(c, x, y, 5, 3, true);
        kso_hline(c, x + 7, y + 1, 5, true);
        if (total > 0u && i == latest) kso_rect(c, x - 1, y - 1, 7, 5, true);
    }
}

/* A small open hilt: modifier sockets left, layer sockets right. */
static void draw_hilt_schematic(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 51, 26, "HILT", true);
    kso_hline(c, 42, 35, 19, true);
    kso_vline(c, 47, 38, 32, true);
    kso_vline(c, 55, 38, 32, true);
    kso_hline(c, 47, 69, 9, true);
    for (int y = 42; y <= 63; y += 7) kso_hline(c, 49, y, 5, true);
    kso_fill_rect(c, 46, 71, 10, 2, true);

    for (unsigned i = 0u; i < 4u; i++) {
        int y = 39 + (int)i * 7;
        kso_draw_text(c, 37, y, MOD_LETTERS[i], true);
        kso_fill_rect(c, 47, y + 1, 2, 2, false);
        draw_notch(c, 43, y, (s->mods & MOD_BITS[i]) != 0u);
        kso_fill_rect(c, 54, y + 1, 2, 2, false);
        draw_notch(c, 57, y, (s->layer & (1u << i)) != 0u);
    }
}

static void draw_lock_pin(kso_canvas_t *c, int x, int y,
                          const char *label, bool on) {
    if (on) kso_fill_rect(c, x, y, 7, 9, true);
    else kso_rect(c, x, y, 7, 9, true);
    kso_draw_text_centered(c, x + 3, y + 1, label, !on);
    kso_px(c, x + 3, y - 1, true);
}

static void draw_locks(kso_canvas_t *c, uint8_t locks) {
    kso_draw_text(c, 2, 88, "LOCK", true);
    for (unsigned i = 0u; i < 4u; i++) {
        draw_lock_pin(c, 30 + (int)i * 8, 87, LOCK_LETTERS[i],
                      (locks & LOCK_BITS[i]) != 0u);
    }
}

static void draw_wpm_heat(kso_canvas_t *c, uint8_t wpm) {
    char buf[11];
    const char *number = fmt_u32(buf, (uint32_t)wpm);
    unsigned heat = ((uint32_t)wpm * HEAT_PIPS + 127u) / 255u;
    kso_draw_text(c, 2, 100, "WPM", true);
    kso_draw_text(c, 22, 100, number, true);
    for (unsigned i = 0u; i < HEAT_PIPS; i++) {
        int x = 43 + (int)i * 3;
        if (i < heat) kso_fill_rect(c, x, 100, 2, 7, true);
        else kso_rect(c, x, 100, 2, 7, true);
    }
}

/* Copy a prefix and at most ten total characters, marking truncation with >. */
static void make_caption(char *buf, const char *prefix, const char *text) {
    int n = 0;
    int i = 0;
    while (n < 10 && prefix[n] != '\0') {
        buf[n] = prefix[n];
        n++;
    }
    while (i < 32 && n < 10 && text[i] != '\0') {
        buf[n] = text[i];
        n++;
        i++;
    }
    if (n > 0 && i < 32 && text[i] != '\0') buf[n - 1] = '>';
    buf[n] = '\0';
}

static void draw_layer_caption(kso_canvas_t *c, const kso_state_t *s) {
    char prefix[6];
    char buf[11];
    int n = 0;
    prefix[n++] = 'L';
    if (s->layer >= 100u) {
        prefix[n++] = (char)('0' + (s->layer / 100u) % 10u);
        prefix[n++] = (char)('0' + (s->layer / 10u) % 10u);
        prefix[n++] = (char)('0' + s->layer % 10u);
    } else if (s->layer >= 10u) {
        prefix[n++] = (char)('0' + (s->layer / 10u) % 10u);
        prefix[n++] = (char)('0' + s->layer % 10u);
    } else {
        prefix[n++] = (char)('0' + s->layer % 10u);
    }
    prefix[n++] = ':';
    prefix[n] = '\0';
    make_caption(buf, prefix, s->layer_name[0] ? s->layer_name : "BASE");
    kso_draw_text(c, 2, 111, buf, true);
}

static void draw_total(kso_canvas_t *c, uint32_t total) {
    char buf[11];
    const char *number = fmt_u32(buf, total);
    int width = kso_text_width(number);
    /* Very large counters get the whole row rather than colliding with SUM. */
    if (width <= 40) kso_draw_text(c, 2, 77, "SUM", true);
    kso_draw_text(c, 62 - width, 77, number, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    char key_caption[11];

    kso_draw_text_centered(c, 32, 2, "TEMPER", true);
    kso_draw_text_centered(c, 32, 11, "LEDGER", true);
    kso_hline(c, 2, 20, 60, true);

    draw_ledger(c, total);
    draw_hilt_schematic(c, s);
    draw_total(c, total);
    draw_locks(c, s->locks);
    draw_wpm_heat(c, s->wpm);

    draw_layer_caption(c, s);
    make_caption(key_caption, "K:", s->last_key[0] ? s->last_key : "READY");
    kso_draw_text(c, 2, 121, key_caption, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
