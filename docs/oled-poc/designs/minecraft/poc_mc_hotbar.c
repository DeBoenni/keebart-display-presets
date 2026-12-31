// Animation: events
/*
 * PoC 964 — "Hotbar & Items" (OLED 64x128, Sofle Choc Pro).
 *
 * Pure event-driven HUD: no dependence on now_ms, redrawn only when a key or
 * status changes. The active layer selects the highlighted hotbar slot.
 *
 * Left:  title, the selected item as a large 3x-scaled glyph with its name,
 *        layer/key counters, and the 9-slot hotbar along the bottom with a
 *        filled selection box around the active slot.
 * Right: the same 9-slot strip up top, C/S/A/G modifier chips, N/C/S/W lock
 *        cells that light when active, WPM/layer/item readouts and the
 *        layer-name marquee.
 */
#include "oled_canvas.h"

/* Nine original 5x7 item glyphs, row-major, MSB = leftmost pixel. */
static const uint8_t HB_GLYPH[9][7] = {
    {0x20, 0x20, 0x20, 0x70, 0x20, 0x20, 0x20}, /* sword  */
    {0xF8, 0xA0, 0x20, 0x20, 0x20, 0x20, 0x20}, /* pick   */
    {0xE0, 0xF0, 0x60, 0x20, 0x20, 0x20, 0x20}, /* axe    */
    {0x70, 0x70, 0x70, 0x20, 0x20, 0x20, 0x20}, /* spade  */
    {0x20, 0x70, 0x20, 0x20, 0x20, 0x20, 0x20}, /* torch  */
    {0x20, 0x70, 0xF8, 0xF8, 0x70, 0x70, 0x00}, /* food   */
    {0x88, 0x50, 0x20, 0x50, 0x88, 0x00, 0x00}, /* bow    */
    {0xF8, 0xA8, 0x50, 0xA8, 0xF8, 0x00, 0x00}, /* block  */
    {0x70, 0xF8, 0xF8, 0x70, 0x00, 0x00, 0x00}  /* pearl  */
};

static const char *const HB_NAMES[9] = {
    "SWORD", "PICK", "AXE", "SPADE", "TORCH", "FOOD", "BOW", "BLOCK", "PEARL"
};

static void hb_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* One 7x10 hotbar slot; the selected slot is filled with an inverted glyph. */
static void hb_slot(kso_canvas_t *c, int x, int y, int item, bool selected) {
    kso_rect(c, x, y, 7, 10, true);
    if (selected) {
        kso_fill_rect(c, x + 1, y + 1, 5, 8, true);
        kso_blit_mask(c, x + 1, y + 2, 5, 7, HB_GLYPH[item], false);
        kso_rect(c, x - 1, y - 1, 9, 12, true);
    } else {
        kso_blit_mask(c, x + 1, y + 2, 5, 7, HB_GLYPH[item], true);
    }
}

/* Small labelled chip, filled with an inverted letter when active. */
static void hb_chip(kso_canvas_t *c, int x, int y, char ch, bool on) {
    kso_rect(c, x, y, 14, 10, true);
    if (on) {
        kso_fill_rect(c, x + 1, y + 1, 12, 8, true);
        kso_draw_char(c, x + 4, y + 2, ch, false);
    } else {
        kso_draw_char(c, x + 4, y + 2, ch, true);
    }
}

static void hb_render_left(kso_canvas_t *c, const kso_state_t *s) {
    int sel = (int)(s->layer % 9u);
    kso_draw_text_centered(c, 32, 2, "HOTBAR", true);
    kso_hline(c, 0, 10, 64, true);

    /* Selected item as a 3x-scaled glyph inside a frame. */
    int gx = 32 - 7, gy = 22;
    kso_rect(c, gx - 3, gy - 3, 21, 27, true);
    for (int j = 0; j < 7; j++) {
        uint8_t row = HB_GLYPH[sel][j];
        for (int i = 0; i < 5; i++) {
            if (row & (uint8_t)(0x80u >> i)) {
                kso_fill_rect(c, gx + i * 3, gy + j * 3, 3, 3, true);
            }
        }
    }
    kso_draw_text_centered(c, 32, 56, HB_NAMES[sel], true);

    kso_draw_text(c, 2, 70, "LAYER", true);
    hb_draw_u32(c, 44, 70, s->layer);
    kso_draw_text(c, 2, 80, "KEYS", true);
    hb_draw_u32(c, 44, 80, s->left_presses + s->right_presses);
    kso_draw_text(c, 2, 90, "LAST", true);
    if (s->last_key[0]) kso_draw_text(c, 32, 90, s->last_key, true);

    kso_hline(c, 0, 113, 64, true);
    for (int i = 0; i < 9; i++) hb_slot(c, i * 7, 115, i, i == sel);
}

static void hb_render_right(kso_canvas_t *c, const kso_state_t *s) {
    int sel = (int)(s->layer % 9u);
    kso_draw_text_centered(c, 32, 1, "SLOTS", true);
    for (int i = 0; i < 9; i++) hb_slot(c, i * 7, 9, i, i == sel);
    kso_hline(c, 0, 21, 64, true);

    static const char MOD_CH[4] = {'C', 'S', 'A', 'G'};
    static const char LOCK_CH[4] = {'N', 'C', 'S', 'W'};
    kso_draw_text(c, 2, 25, "MODS", true);
    for (int k = 0; k < 4; k++) {
        hb_chip(c, k * 16, 34, MOD_CH[k], (s->mods & (uint8_t)(1u << k)) != 0);
    }
    kso_draw_text(c, 2, 47, "LOCKS", true);
    for (int k = 0; k < 4; k++) {
        hb_chip(c, k * 16, 56, LOCK_CH[k], (s->locks & (uint8_t)(1u << k)) != 0);
    }

    kso_draw_text(c, 2, 72, "WPM", true);
    hb_draw_u32(c, 40, 72, s->wpm);
    kso_draw_text(c, 2, 82, "LAYER", true);
    hb_draw_u32(c, 44, 82, s->layer);
    kso_draw_text(c, 2, 92, "ITEM", true);
    kso_draw_text(c, 32, 92, HB_NAMES[sel], true);

    kso_hline(c, 0, 104, 64, true);
    const char *ln = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 108, ln, 0u, true);
    kso_draw_text_centered(c, 32, 120, "HOTBAR", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) hb_render_left(c, s);
    else hb_render_right(c, s);
}
