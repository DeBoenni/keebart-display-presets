// Animation: events
/*
 * PoC 225 — "Catchment Oath" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraw only on key/status change (lowest power). The complete
 * frame is a pure function of the state snapshot; there is no clock-driven
 * motion and no persistent state. The combined press counter walks one filled
 * droplet through three catchment chambers. Modifier and lock bits are outer
 * seals: filled means sealed/active, outlined means unsealed/inactive.
 *
 * Left:  a large symmetrical hexagonal sigil with three original outlined
 *        vessels, connecting channels, eight labeled outer seal marks, one
 *        counter-derived droplet, and a WATER/DRY caption.
 * Right: a water ledger with separate L/R inflow columns and counters, WPM
 *        intensity pips, numeric layer and clipped layer-name captions,
 *        truncated last-key text, and four sealed/unsealed lock marks.
 *
 * All artwork is original geometric pixel work, not a copied insignia,
 * character design, logo, or sprite. Text is limited to short genre references.
 */
#include "oled_canvas.h"

#define OATH_VESSEL_TOP 27
#define OATH_VESSEL_LOW 66
#define OATH_DROP_W 5
#define OATH_DROP_H 7

/* Original 5x7 droplet, row-major MSB-first 1bpp. */
static const uint8_t OATH_DROPLET[OATH_DROP_H] = {
    0x20u, /* ..#.. */
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0xF8u, /* ##### */
    0xF8u, /* ##### */
    0x70u, /* .###. */
    0x20u  /* ..#.. */
};

/* Bit order is CTRL/SHIFT/ALT/GUI and NUM/CAPS/SCROLL/CAPS_WORD. */
static const uint8_t OATH_MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const uint8_t OATH_LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};
static const char OATH_MOD_LABELS[5] = "CSAG";
static const char OATH_LOCK_LABELS[5] = "NCSW";

static uint32_t oath_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static uint32_t oath_press_total(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Right-aligned unsigned decimal, with a visible ~ when a column is too narrow. */
static void oath_draw_u32_right(kso_canvas_t *c, int right, int y,
                                uint32_t value, int max_chars) {
    char buf[11];
    int pos = 10;
    int len;
    const char *digits;

    if (max_chars <= 0) return;
    buf[pos] = '\0';
    do {
        buf[--pos] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    digits = buf + pos;
    len = 10 - pos;

    if (len > max_chars) {
        int keep = max_chars - 1;
        int start = right - (max_chars * 6 - 1);
        kso_draw_char(c, start, y, '~', true);
        if (keep > 0) {
            kso_draw_text(c, start + 6, y, digits + len - keep, true);
        }
    } else {
        kso_draw_text(c, right - kso_text_width(digits), y, digits, true);
    }
}

/* Fixed-width text clipping: events mode never needs a scrolling marquee. */
static void oath_draw_clipped(kso_canvas_t *c, int x, int y,
                              const char *text, int max_chars) {
    int i;
    for (i = 0; i < max_chars && text[i] != '\0'; i++) {
        kso_draw_char(c, x + i * 6, y, text[i], true);
    }
}

/* A small tagged seal; active seals are inverted for a strong status read. */
static void oath_seal_cell(kso_canvas_t *c, int x, int y, int w, int h,
                           char label, bool active) {
    char text[2] = { label, '\0' };
    if (active) {
        kso_fill_round_rect(c, x, y, w, h, 2, true);
    } else {
        kso_round_rect(c, x, y, w, h, 2, true);
    }
    kso_draw_text_centered(c, x + w / 2, y + (h - 7) / 2, text, !active);
    kso_px(c, x + w / 2, y - 1, true);
}

/* One angular, open vessel: lip, neck, shoulder, body, foot, and side ports. */
static void oath_vessel(kso_canvas_t *c, int cx, int top) {
    /* Clear the inside after channels are drawn so every vessel stays outlined. */
    kso_fill_rect(c, cx - 6, top + 7, 13, 14, false);

    kso_hline(c, cx - 3, top, 7, true);
    kso_vline(c, cx - 4, top + 1, 5, true);
    kso_vline(c, cx + 4, top + 1, 5, true);
    kso_line(c, cx - 4, top + 5, cx - 7, top + 8, true);
    kso_line(c, cx + 4, top + 5, cx + 7, top + 8, true);
    kso_hline(c, cx - 7, top + 8, 15, true);
    kso_line(c, cx - 7, top + 8, cx - 5, top + 20, true);
    kso_line(c, cx + 7, top + 8, cx + 5, top + 20, true);
    kso_hline(c, cx - 5, top + 20, 11, true);
    kso_vline(c, cx - 3, top + 21, 2, true);
    kso_vline(c, cx + 3, top + 21, 2, true);
    kso_hline(c, cx - 5, top + 22, 11, true);

    kso_px(c, cx - 8, top + 11, true);
    kso_px(c, cx + 8, top + 11, true);
    kso_hline(c, cx - 6, top + 17, 3, true);
    kso_hline(c, cx + 4, top + 17, 3, true);
}

/* Fixed outer hexagon and the channels joining the three vessels. */
static void oath_emblem_frame(kso_canvas_t *c) {
    kso_line(c, 32, 21, 50, 32, true);
    kso_line(c, 50, 32, 50, 86, true);
    kso_line(c, 50, 86, 32, 99, true);
    kso_line(c, 32, 99, 14, 86, true);
    kso_line(c, 14, 86, 14, 32, true);
    kso_line(c, 14, 32, 32, 21, true);
}

static void oath_channels(kso_canvas_t *c) {
    /* Top vessel to the central catchment hub. */
    kso_line(c, 32, 50, 32, 53, true);
    kso_line(c, 32, 53, 35, 56, true);
    kso_line(c, 35, 56, 32, 59, true);
    kso_line(c, 32, 59, 29, 56, true);
    kso_line(c, 29, 56, 32, 53, true);

    /* Hub to both lower vessel necks, plus their common return channel. */
    kso_line(c, 32, 59, 21, 65, true);
    kso_line(c, 32, 59, 43, 65, true);
    kso_line(c, 29, 77, 35, 77, true);
    kso_line(c, 21, 89, 21, 93, true);
    kso_line(c, 43, 89, 43, 93, true);
    kso_line(c, 21, 93, 32, 97, true);
    kso_line(c, 43, 93, 32, 97, true);
}

/* Sparse deterministic mineral flecks, placed before the open vessels. */
static void oath_grains(kso_canvas_t *c) {
    for (uint32_t i = 0u; i < 12u; i++) {
        uint32_t h = oath_hash(i + 5u);
        int x = 16 + (int)(h & 31u);
        int y = 25 + (int)((h >> 2) & 63u);
        if ((h & 3u) != 0u) kso_px(c, x, y, true);
    }
}

/* Exactly one filled droplet; the combined counter selects its chamber. */
static void oath_droplet(kso_canvas_t *c, uint32_t total) {
    uint32_t chamber = total % 3u;
    int cx = chamber == 0u ? 32 : (chamber == 1u ? 21 : 43);
    int top = chamber == 0u ? OATH_VESSEL_TOP : OATH_VESSEL_LOW;

    kso_fill_rect(c, cx - 2, top + 11, OATH_DROP_W, OATH_DROP_H, false);
    kso_blit_mask(c, cx - 2, top + 11, OATH_DROP_W, OATH_DROP_H,
                  OATH_DROPLET, true);
}

static void oath_outer_seals(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 4; i++) {
        int y = 29 + i * 16;
        kso_hline(c, 10, y + 5, 4, true);
        kso_hline(c, 50, y + 5, 4, true);
        oath_seal_cell(c, 1, y, 9, 11, OATH_MOD_LABELS[i],
                       (s->mods & OATH_MOD_BITS[i]) != 0u);
        oath_seal_cell(c, 54, y, 9, 11, OATH_LOCK_LABELS[i],
                       (s->locks & OATH_LOCK_BITS[i]) != 0u);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = oath_press_total(s);
    bool water = (s->left_presses | s->right_presses) != 0u;

    kso_draw_text_centered(c, 32, 2, "CATCHMENT", true);
    kso_draw_text_centered(c, 32, 11, "OATH", true);

    oath_emblem_frame(c);
    oath_grains(c);
    oath_channels(c);
    oath_vessel(c, 32, OATH_VESSEL_TOP);
    oath_vessel(c, 21, OATH_VESSEL_LOW);
    oath_vessel(c, 43, OATH_VESSEL_LOW);
    oath_droplet(c, total);
    oath_outer_seals(c, s);

    kso_draw_text_centered(c, 32, 108, water ? "WATER" : "DRY", true);
    kso_draw_text_centered(c, 32, 119, "L + R", true);
}

/* One ledger column: eight counter-derived inflow segments and a numeric total. */
static void oath_inflow_column(kso_canvas_t *c, int x, char label,
                               uint32_t value) {
    int level = (int)(value % 9u);
    char text[2] = { label, '\0' };

    kso_draw_text_centered(c, x + 13, 19, text, true);
    kso_round_rect(c, x, 28, 26, 27, 3, true);
    for (int i = 0; i < 8; i++) {
        int y = 50 - i * 3;
        if (i < level) {
            kso_fill_rect(c, x + 4, y, 18, 2, true);
        } else {
            kso_px(c, x + 4, y + 1, true);
            kso_px(c, x + 21, y + 1, true);
        }
    }
    oath_draw_u32_right(c, x + 25, 56, value, 4);
}

static void oath_wpm_pips(kso_canvas_t *c, uint8_t wpm) {
    int level = (int)(((uint32_t)wpm * 8u + 127u) / 255u);
    if (level > 8) level = 8;

    kso_draw_text(c, 2, 65, "WPM", true);
    oath_draw_u32_right(c, 60, 65, wpm, 3);
    for (int i = 0; i < 8; i++) {
        int x = 2 + i * 8;
        if (i < level) kso_fill_rect(c, x, 75, 5, 5, true);
        else kso_rect(c, x, 75, 5, 5, true);
    }
}

static void oath_lock_ledger(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 110, "SEALS", true);
    for (int i = 0; i < 4; i++) {
        oath_seal_cell(c, 2 + i * 15, 119, 13, 8, OATH_LOCK_LABELS[i],
                       (s->locks & OATH_LOCK_BITS[i]) != 0u);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    const char *key = s->last_key[0] != '\0' ? s->last_key : "-";

    kso_draw_text_centered(c, 32, 2, "LEDGER", true);
    kso_draw_text_centered(c, 32, 11, "INFLOW", true);
    oath_inflow_column(c, 3, 'L', s->left_presses);
    oath_inflow_column(c, 35, 'R', s->right_presses);
    oath_wpm_pips(c, s->wpm);

    kso_draw_text(c, 2, 83, "LAYER", true);
    oath_draw_u32_right(c, 60, 83, s->layer, 3);
    kso_draw_text(c, 2, 92, "NAME", true);
    oath_draw_clipped(c, 28, 92, lname, 6);
    kso_draw_text(c, 2, 101, "KEY", true);
    oath_draw_clipped(c, 24, 101, key, 6);
    oath_lock_ledger(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
