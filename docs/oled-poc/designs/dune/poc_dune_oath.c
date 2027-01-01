// Animation: balanced
/*
 * PoC 225 — "Catchment Oath" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle. Every frame is
 * a pure function of the state snapshot and now_ms; no persistent state. The
 * combined press counter walks one filled droplet through three catchment
 * chambers with eased, arcing motion. Modifier and lock bits are outer
 * seals: filled means sealed/active, outlined means unsealed/inactive.
 *
 * Motion: ease-in-out family. HERO: the catchment droplet — on each press it
 * dips for one 100 ms frame (anticipation), travels to its new chamber on an
 * eased arc (ease_in_out plus a perpendicular sine offset, 400 ms), and the
 * destination vessel settles with a 200 ms Bayer-dithered ripple that fades
 * on ease_in (follow-through). SUPPORT: the WATER/DRY caption crossfades
 * through a 4x4 Bayer dither over 200 ms (ease_out) on the first press.
 * STAGGER + FOLLOW-THROUGH: after the droplet lands, the two other vessels
 * answer with smaller Bayer ripples 100 ms and 200 ms later — the catchment
 * echo travels through the connecting channels (300 ms total, under the
 * 500 ms cap). TEXTURE: mineral grains and the hex frame hold still as the
 * anchor; on the ledger, a light band sweeps up each inflow column on a
 * 3200 ms loop — the R column trailing the L column by one 100 ms frame —
 * inverting pixels through the Bayer dither. All durations are multiples
 * of 100 ms; exactly one hero per frame.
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

#define OATH_ANTICIPATION_MS 100u /* 1-frame dip before the droplet travels */
#define OATH_TRAVEL_MS       400u /* eased arc between chambers */

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer ordered-dither matrix; pixel painted if threshold < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither pixel: level 0..16 simulates opacity on the 1-bit panel. */
static inline void dither_px(kso_canvas_t *c, int x, int y, int level, bool on) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, on);
}

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: gentle start, fast end (exits). */
static inline int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* t in [0,256] -> [0,256]: symmetric S-curve (moves/repositions). */
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256) + 8u); /* cos: 127 -> -127 */
    return (127 - c) * 128 / 127;
}

/* Elapsed time as 0..256 progress over a 100 ms-quantized duration. */
static inline int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0u || elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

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

/* Fixed-width text clipping: short captions never need a scrolling marquee. */
static void oath_draw_clipped(kso_canvas_t *c, int x, int y,
                              const char *text, int max_chars) {
    int i;
    for (i = 0; i < max_chars && text[i] != '\0'; i++) {
        kso_draw_char(c, x + i * 6, y, text[i], true);
    }
}

/* Centered text gated through the Bayer dither for crossfade captions. */
static void oath_dither_text_centered(kso_canvas_t *c, int cx, int y,
                                      const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (const char *p = text; *p; p++, x += 6) {
        unsigned char u = (unsigned char)*p;
        const uint8_t *cols;
        if (u < 32u || u > 126u) u = '?';
        cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row))
                    dither_px(c, x + col, y + row, level, true);
            }
        }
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

/* HERO: exactly one filled droplet; the combined counter selects its
 * chamber. Anticipation: a 100 ms dip at the old chamber. Travel: a 400 ms
 * ease_in_out arc (perpendicular sine offset) to the new chamber.
 * Follow-through: a 200 ms Bayer-dithered ripple settles around the
 * destination vessel after the droplet lands. */
static void oath_droplet(kso_canvas_t *c, const kso_state_t *s, uint32_t total) {
    uint32_t chamber = total % 3u;
    int cx = chamber == 0u ? 32 : (chamber == 1u ? 21 : 43);
    int top = chamber == 0u ? OATH_VESSEL_TOP : OATH_VESSEL_LOW;
    uint32_t age = s->last_press_ms != 0u ?
                   s->now_ms - s->last_press_ms : 1000u;
    int x = cx - 2;
    int y = top + 11;

    if (total > 0u && age < OATH_ANTICIPATION_MS + OATH_TRAVEL_MS) {
        uint32_t pch = (total - 1u) % 3u;
        int px = pch == 0u ? 32 : (pch == 1u ? 21 : 43);
        int ptop = pch == 0u ? OATH_VESSEL_TOP : OATH_VESSEL_LOW;
        if (age < OATH_ANTICIPATION_MS) {
            /* Anticipation: 1-frame dip at the previous chamber. */
            x = px - 2;
            y = ptop + 12;
        } else {
            int t = ease_in_out(progress256(age - OATH_ANTICIPATION_MS,
                                            OATH_TRAVEL_MS));
            int arc;
            x = (px - 2) + (x - (px - 2)) * t / 256;
            y = (ptop + 11) + (y - (ptop + 11)) * t / 256;
            /* Arc: perpendicular sine offset so the path curves. */
            arc = kso_sin32((uint32_t)(t / 8)) * 3 / 127;
            x += arc;
            y -= arc / 2;
        }
    }

    kso_fill_rect(c, cx - 2, top + 11, OATH_DROP_W, OATH_DROP_H, false);
    for (int j = 0; j < OATH_DROP_H; j++) {
        for (int i = 0; i < OATH_DROP_W; i++) {
            if (OATH_DROPLET[j] & (uint8_t)(0x80u >> i))
                kso_px(c, x + i, y + j, true);
        }
    }

    /* Follow-through ripple around the destination vessel. */
    if (total > 0u &&
        age >= OATH_ANTICIPATION_MS + OATH_TRAVEL_MS &&
        age < OATH_ANTICIPATION_MS + OATH_TRAVEL_MS + 200u) {
        uint32_t since = age - OATH_ANTICIPATION_MS - OATH_TRAVEL_MS;
        int level = 16 - (ease_in(progress256(since, 200u)) * 16) / 256;
        int rx = 8 + (int)(since / 100u) * 2;
        for (uint32_t i = 0u; i < 16u; i++) {
            int rip_x = cx + kso_sin32(i * 2u + 8u) * rx / 127;
            int rip_y = top + 14 + kso_sin32(i * 2u) * (rx / 2) / 127;
            dither_px(c, rip_x, rip_y, level, true);
        }
    }
}

/* STAGGER + FOLLOW-THROUGH: after the droplet lands, the two other vessels
 * answer with a smaller Bayer ripple 100 ms and 200 ms later — the
 * catchment echo travels through the connecting channels (300 ms total,
 * under the 500 ms cap), each echo fading on ease_in. */
static void oath_echo_ripples(kso_canvas_t *c, const kso_state_t *s,
                              uint32_t total) {
    uint32_t land = OATH_ANTICIPATION_MS + OATH_TRAVEL_MS; /* 500 ms */
    uint32_t chamber;
    uint32_t age;
    int echo = 0;

    if (total == 0u || s->last_press_ms == 0u) return;
    age = s->now_ms - s->last_press_ms;
    chamber = total % 3u;
    for (uint32_t v = 0u; v < 3u; v++) {
        uint32_t start;
        uint32_t since;
        int level;
        int cx;
        int top;
        int rx;
        if (v == chamber) continue;
        echo++;
        start = land + (uint32_t)echo * 100u;
        if (age < start || age >= start + 200u) continue;
        since = age - start;
        level = 16 - (ease_in(progress256(since, 200u)) * 16) / 256;
        cx = v == 0u ? 32 : (v == 1u ? 21 : 43);
        top = v == 0u ? OATH_VESSEL_TOP : OATH_VESSEL_LOW;
        rx = 6 + (int)(since / 100u) * 2;
        for (uint32_t i = 0u; i < 12u; i++) {
            int rip_x = cx + kso_sin32(i * 2u + 8u) * rx / 127;
            int rip_y = top + 14 + kso_sin32(i * 2u) * (rx / 2) / 127;
            dither_px(c, rip_x, rip_y, level, true);
        }
    }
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
    oath_droplet(c, s, total);
    oath_echo_ripples(c, s, total);
    oath_outer_seals(c, s);

    /* SUPPORT: the WATER/DRY caption crossfades through the Bayer dither
     * over 200 ms (ease_out) when the first press changes it. */
    if (water && total == 1u) {
        uint32_t age = s->last_press_ms != 0u ?
                       s->now_ms - s->last_press_ms : 1000u;
        if (age < 200u) {
            int level = (ease_out(progress256(age, 200u)) * 16) / 256;
            oath_dither_text_centered(c, 32, 108, "DRY", 16 - level);
            oath_dither_text_centered(c, 32, 108, "WATER", level);
        } else {
            kso_draw_text_centered(c, 32, 108, "WATER", true);
        }
    } else {
        kso_draw_text_centered(c, 32, 108, water ? "WATER" : "DRY", true);
    }
    kso_draw_text_centered(c, 32, 119, "L + R", true);
}

/* One ledger column: eight counter-derived inflow segments and a numeric total. */
static void oath_inflow_column(kso_canvas_t *c, int x, char label,
                               uint32_t value, uint32_t now_ms,
                               uint32_t phase_offset) {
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

    /* TEXTURE + STAGGER: a light band sweeps up the column on a 3200 ms
     * loop (32 x 100 ms steps), the R column trailing the L column by one
     * frame via phase_offset. It inverts pixels only where the Bayer
     * threshold passes, so it shimmers over filled and empty segments
     * alike — liquid catching the light — and fades at both loop ends. */
    {
        uint32_t pos = (now_ms / 100u + phase_offset) % 32u;
        int band_y = 50 - (int)(pos * 21u / 32u);
        int glisten = 8 + (kso_sin32(pos) * 8) / 127;
        for (int bx = x + 4; bx < x + 22; bx++) {
            dither_px(c, bx, band_y, glisten,
                      !kso_get_px(c, bx, band_y));
        }
    }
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
    oath_inflow_column(c, 3, 'L', s->left_presses, s->now_ms, 0u);
    oath_inflow_column(c, 35, 'R', s->right_presses, s->now_ms, 1u);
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
