// Animation: balanced
/*
 * PoC 964 — "Hotbar & Items" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttled when idle. The active layer
 * selects the highlighted hotbar slot; a recent keypress triggers eased
 * motion on the selection box, item glyph, and status chips.
 *
 * Motion: selection box pops with ease-out-back overshoot on each press;
 * the 3x item glyph eases in from above; mod/lock chips crossfade in a
 * staggered 100ms wave when recently toggled (Bayer-dithered density via
 * kmo_dither_px instead of a hard on/off toggle); layer-name marquee
 * scrolls continuously.
 *
 * Left:  title, the selected item as a large 3x-scaled glyph with its name,
 *        layer/key counters, and the 9-slot hotbar along the bottom with a
 *        filled selection box around the active slot.
 * Right: the same 9-slot strip up top, C/S/A/G modifier chips, N/C/S/W lock
 *        cells that light when active, WPM/layer/item readouts and the
 *        layer-name marquee.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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

/* One 7x10 hotbar slot; the selected slot is filled with an inverted glyph.
 * pop = 0..1000 eased progress for the selection box overshoot animation. */
static void hb_slot(kso_canvas_t *c, int x, int y, int item, bool selected, int pop) {
    kso_rect(c, x, y, 7, 10, true);
    if (selected) {
        kso_fill_rect(c, x + 1, y + 1, 5, 8, true);
        kso_blit_mask(c, x + 1, y + 2, 5, 7, HB_GLYPH[item], false);
        /* Selection box scales with eased pop: 0 -> normal, 1000 -> 1px larger (overshoot) */
        int grow = pop * 2 / 1000; /* 0..2 px expansion */
        kso_rect(c, x - 1 - grow, y - 1 - grow, 9 + 2 * grow, 12 + 2 * grow, true);
    } else {
        kso_blit_mask(c, x + 1, y + 2, 5, 7, HB_GLYPH[item], true);
    }
}

/* Small labelled chip. During the staggered flash window the chip
 * crossfades between its filled and outline states through the 4x4 Bayer
 * matrix (was a hard on/off toggle). flash = 0..1000 eased progress. */
static void hb_chip(kso_canvas_t *c, int x, int y, char ch, bool on, int flash) {
    int lvl = on ? 16 : 0;
    if (flash > 0 && flash < 1000) {
        int tri = (flash / 100) % 20; /* 0..19 */
        if (tri > 10) tri = 20 - tri;  /* 0..10..0 triangle */
        lvl = tri * 16 / 10;           /* 0..16..0 density */
        if (!on) lvl = 16 - lvl;
    }
    kso_rect(c, x, y, 14, 10, true);
    for (int yy = y + 1; yy < y + 9; yy++) {
        for (int xx = x + 1; xx < x + 13; xx++) kmo_dither_px(c, xx, yy, lvl);
    }
    /* Glyph crossfades oppositely: carved out of the fill in the filled
       state, lit on the outline state. */
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                int cl = 16 - lvl;
                if (cl <= 0) kso_px(c, x + 4 + col, y + 2 + row, false);
                else kmo_dither_px(c, x + 4 + col, y + 2 + row, cl);
            }
        }
    }
}

static void hb_render_left(kso_canvas_t *c, const kso_state_t *s) {
    int sel = (int)(s->layer % 9u);
    uint32_t age = s->now_ms - s->last_press_ms;

    /* Eased selection pop: 300ms ease-out-back overshoot on fresh press.
     * When idle, a slow ambient sine pulse keeps the panel breathing. */
    int pop;
    if (age < 300u) {
        pop = kmo_ease_out_back(age, 300u);
    } else {
        pop = 800 + (kso_sin32(s->now_ms / 400u) + 127) * 200 / 254; /* 800..1000 ambient pulse */
    }

    /* Eased glyph entrance + ambient bob (defined below with the glyph) */

    kso_draw_text_centered(c, 32, 2, "HOTBAR", true);
    kso_hline(c, 0, 10, 64, true);

    /* Selected item as a 3x-scaled glyph inside a frame.
     * On fresh press: slides down with ease-out. When idle: gentle sine bob. */
    int glyph_dy;
    if (age < 200u) {
        glyph_dy = (1000 - kmo_ease_out(age, 200u)) * 8 / 1000;
    } else {
        glyph_dy = kso_sin32(s->now_ms / 200u) * 2 / 127; /* ±2px ambient bob */
    }
    int gx = 32 - 7, gy = 22 + glyph_dy;
    kso_rect(c, gx - 3, gy - 3, 21, 27, true);
    for (int j = 0; j < 7; j++) {
        uint8_t row = HB_GLYPH[sel][j];
        for (int i = 0; i < 5; i++) {
            if (row & (uint8_t)(0x80u >> i)) {
                kso_fill_rect(c, gx + i * 3, gy + j * 3, 3, 3, true);
            }
        }
    }
    kso_draw_text_centered(c, 32, 56 + glyph_dy, HB_NAMES[sel], true);

    kso_draw_text(c, 2, 70, "LAYER", true);
    hb_draw_u32(c, 44, 70, s->layer);
    kso_draw_text(c, 2, 80, "KEYS", true);
    hb_draw_u32(c, 44, 80, s->left_presses + s->right_presses);
    kso_draw_text(c, 2, 90, "LAST", true);
    if (s->last_key[0]) kso_draw_text(c, 32, 90, s->last_key, true);

    kso_hline(c, 0, 113, 64, true);
    for (int i = 0; i < 9; i++) hb_slot(c, i * 7, 115, i, i == sel, i == sel ? pop : 0);
}

static void hb_render_right(kso_canvas_t *c, const kso_state_t *s) {
    int sel = (int)(s->layer % 9u);
    uint32_t age = s->now_ms - s->last_press_ms;

    /* Eased selection pop: 300ms ease-out-back overshoot on fresh press.
     * When idle, a slow ambient sine pulse keeps the panel breathing. */
    int pop;
    if (age < 300u) {
        pop = kmo_ease_out_back(age, 300u);
    } else {
        pop = 800 + (kso_sin32(s->now_ms / 400u) + 127) * 200 / 254; /* 800..1000 ambient pulse */
    }

    /* Staggered chip flash: 800ms window, each chip offset by 100ms */
    int chip_flash = age < 800u ? (int)(age * 1000u / 800u) : 0;

    kso_draw_text_centered(c, 32, 1, "SLOTS", true);
    for (int i = 0; i < 9; i++) hb_slot(c, i * 7, 9, i, i == sel, i == sel ? pop : 0);
    kso_hline(c, 0, 21, 64, true);

    static const char MOD_CH[4] = {'C', 'S', 'A', 'G'};
    static const char LOCK_CH[4] = {'N', 'C', 'S', 'W'};
    kso_draw_text(c, 2, 25, "MODS", true);
    for (int k = 0; k < 4; k++) {
        /* Stagger: each chip's flash is offset by 100ms */
        int f = chip_flash > 0 ? chip_flash - k * 125 : 0;
        if (f < 0) f = 0;
        hb_chip(c, k * 16, 34, MOD_CH[k], (s->mods & (uint8_t)(1u << k)) != 0, f);
    }
    kso_draw_text(c, 2, 47, "LOCKS", true);
    for (int k = 0; k < 4; k++) {
        int f = chip_flash > 0 ? chip_flash - k * 125 : 0;
        if (f < 0) f = 0;
        hb_chip(c, k * 16, 56, LOCK_CH[k], (s->locks & (uint8_t)(1u << k)) != 0, f);
    }

    kso_draw_text(c, 2, 72, "WPM", true);
    hb_draw_u32(c, 40, 72, s->wpm);
    kso_draw_text(c, 2, 82, "LAYER", true);
    hb_draw_u32(c, 44, 82, s->layer);
    kso_draw_text(c, 2, 92, "ITEM", true);
    kso_draw_text(c, 32, 92, HB_NAMES[sel], true);

    kso_hline(c, 0, 104, 64, true);
    const char *ln = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 108, ln, s->now_ms, true);
    kso_draw_text_centered(c, 32, 120, "HOTBAR", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) hb_render_left(c, s);
    else hb_render_right(c, s);
}
