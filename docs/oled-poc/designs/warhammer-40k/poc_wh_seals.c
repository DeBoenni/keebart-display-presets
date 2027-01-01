// Animation: events
/*
 * PoC 54 — "Purity Seals" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven Imperial proclamation: redraws only on key/status changes.
 * The seal register is a pure function of mods/locks. A tiny previous-layer
 * latch on the left detects layer edges; now_ms bounds the resulting 450 ms
 * fresh-ink inverse flash. All artwork is original geometric pixel work.
 *
 * Motion: ease-out on the stamp slam and ink fade-in; ease-in on the ink
 * fade-out and spatter; Bayer dither for the inverse panel fades. HERO:
 * the layer-change proclamation — 100 ms anticipation crouch (panel dips
 * 1 px), 100 ms eased stamp with Bayer fade-in, 100 ms hold, 100 ms Bayer
 * fade-out. Follow-through: ink spatter lands staggered 100 ms apart after
 * the stamp (left at 300 ms, right at 400 ms), each fading over 100 ms.
 * SUPPORT: the seal register rows (static anchor). TEXTURE: parchment
 * fibers (static). The fresh-ink window is 500 ms; all beats are multiples
 * of 100 ms.
 *
 * Left:  a parchment scroll with rolled ends and filigree, the layer name as
 *        a proclamation, and a skull over crossed angular bolts.
 * Right: eight parchment strips for modifiers and locks. Active rows carry a
 *        filled wax seal with ribbon tails; inactive seals are dotted outlines.
 */
#include "oled_canvas.h"

#define WH_FRESH_MS 500u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits and fade-outs. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

static uint8_t wh_previous_layer;
static uint32_t wh_layer_changed_ms;
static bool wh_layer_change_valid;

static const uint8_t WH_SEAL_BITS[8] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI,
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};

static const char WH_SEAL_LABELS[8][7] = {
    "CTRL", "SHIFT", "ALT", "GUI", "NUM", "CAPS", "SCROLL", "C-WORD"
};

/* Original 16x18 skull: clear eye sockets, nostrils and separated teeth. */
static const uint8_t WH_SKULL_MASK[18][2] = {
    {0x07,0xe0}, {0x1f,0xf8}, {0x3f,0xfc}, {0x7f,0xfe},
    {0x7f,0xfe}, {0xff,0xff}, {0xc7,0xe3}, {0xc7,0xe3},
    {0xe7,0xe7}, {0xfd,0xbf}, {0x7c,0x3e}, {0x3f,0xfc},
    {0x1f,0xf8}, {0x0d,0xb0}, {0x0d,0xb0}, {0x0f,0xf0},
    {0x07,0xe0}, {0x03,0xc0}
};

static void wh_diamond(kso_canvas_t *c, int cx, int cy, int r, bool filled, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        int ay = dy < 0 ? -dy : dy;
        int span = r - ay;
        if (filled) {
            kso_hline(c, cx - span, cy + dy, span * 2 + 1, on);
        } else {
            kso_px(c, cx - span, cy + dy, on);
            kso_px(c, cx + span, cy + dy, on);
        }
    }
}

static void wh_scroll_roll(kso_canvas_t *c, int y) {
    kso_round_rect(c, 2, y, 60, 9, 4, true);
    kso_hline(c, 9, y + 2, 46, true);
    kso_hline(c, 9, y + 6, 46, true);
    /* Filled spiral ends make the horizontal cylinders read as rolled paper. */
    kso_fill_circle(c, 6, y + 4, 2, true);
    kso_px(c, 6, y + 4, false);
    kso_fill_circle(c, 57, y + 4, 2, true);
    kso_px(c, 57, y + 4, false);
}

static void wh_parchment_fibers(kso_canvas_t *c) {
    for (uint32_t i = 0u; i < 20u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = 10 + (int)((h >> 24) % 44u);
        int y = 33 + (int)(((h >> 16) & 0xffu) % 79u);
        kso_px(c, x, y, true);
        if ((h & 7u) == 0u) kso_px(c, x + 1, y, true);
    }
}

static void wh_filigree_border(kso_canvas_t *c) {
    kso_vline(c, 7, 20, 88, true);
    kso_vline(c, 56, 20, 88, true);
    kso_hline(c, 14, 13, 36, true);
    kso_hline(c, 14, 115, 36, true);

    /* Angular corner curls, mirrored rather than copied ornament sprites. */
    kso_line(c, 7, 20, 14, 13, true);
    kso_line(c, 56, 20, 49, 13, true);
    kso_line(c, 7, 108, 14, 115, true);
    kso_line(c, 56, 108, 49, 115, true);
    kso_line(c, 10, 20, 10, 16, true);
    kso_line(c, 10, 16, 13, 16, true);
    kso_line(c, 53, 20, 53, 16, true);
    kso_line(c, 53, 16, 50, 16, true);
    kso_line(c, 10, 108, 10, 112, true);
    kso_line(c, 10, 112, 13, 112, true);
    kso_line(c, 53, 108, 53, 112, true);
    kso_line(c, 53, 112, 50, 112, true);

    wh_diamond(c, 7, 64, 2, false, true);
    wh_diamond(c, 56, 64, 2, false, true);
    wh_diamond(c, 32, 13, 2, false, true);
    wh_diamond(c, 32, 115, 2, false, true);
}

static bool wh_fresh_layer_ink(const kso_state_t *s, uint32_t *age) {
    if (s->layer != wh_previous_layer) {
        wh_previous_layer = s->layer;
        wh_layer_changed_ms = s->now_ms;
        wh_layer_change_valid = true;
    }
    if (!wh_layer_change_valid) return false;
    *age = s->now_ms - wh_layer_changed_ms;
    return *age < WH_FRESH_MS;
}

/* The proclamation stamp timeline (all beats 100 ms, window 500 ms):
 *   0-100 ms    anticipation: panel crouches 1 px, normal parchment style
 *   100-200 ms  HERO stamp: inverse ink slams up (ease-out) + Bayer fade-in
 *   200-300 ms  hold: solid inverse panel, eye reads the layer name
 *   300-400 ms  Bayer fade-out (ease-in) + left ink spatter
 *   400-500 ms  normal style + right ink spatter (staggered follow-through) */
static void wh_proclamation(kso_canvas_t *c, const kso_state_t *s, uint32_t age) {
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    int dy = 0;
    int opacity = 0;  /* inverse panel opacity; 0 = normal parchment style */

    if (age < 100u) {
        dy = 1;       /* anticipation crouch */
    } else if (age < 200u) {
        int p = ease_out((int)((age - 100u) * 256u / 100u));
        dy = 1 - p / 256;
        opacity = p * 16 / 256;
    } else if (age < 300u) {
        opacity = 16;
    } else if (age < 400u) {
        opacity = 16 - ease_in((int)((age - 300u) * 256u / 100u)) * 16 / 256;
    }

    /* Clear fibers behind the writing; long names clip instead of scrolling. */
    kso_fill_round_rect(c, 10, 37 + dy, 44, 15, 2, false);
    if (opacity <= 0) {
        kso_round_rect(c, 9, 36 + dy, 46, 17, 3, true);
        kso_draw_marquee_centered(c, 11, 42, 41 + dy, name, 0u, true);
    } else {
        if (opacity >= 16) {
            kso_fill_round_rect(c, 9, 36 + dy, 46, 17, 3, true);
        } else {
            /* Dithered inverse fill through the Bayer matrix. */
            for (int y = 36 + dy; y < 53 + dy; y++) {
                for (int x = 9; x < 55; x++) {
                    if (bayer_lit(x, y, opacity)) kso_px(c, x, y, true);
                }
            }
        }
        kso_draw_marquee_centered(c, 11, 42, 41 + dy, name, 0u, false);
    }

    /* Follow-through stagger: ink spatter lands 100 ms apart after the
     * stamp, each Bayer-fading over its own 100 ms. */
    if (age >= 300u && age < 400u) {
        int spat = 16 - ease_in((int)((age - 300u) * 256u / 100u)) * 16 / 256;
        if (bayer_lit(7, 34, spat)) {
            kso_px(c, 7, 34, true);
            kso_px(c, 8, 34, true);
        }
    }
    if (age >= 400u && age < WH_FRESH_MS) {
        int spat = 16 - ease_in((int)((age - 400u) * 256u / 100u)) * 16 / 256;
        if (bayer_lit(56, 53, spat)) {
            kso_px(c, 56, 53, true);
            kso_px(c, 57, 52, true);
        }
    }
}

static void wh_skull_and_bolts(kso_canvas_t *c) {
    /* Two thick, angular lightning bolts cross behind the skull. */
    kso_line(c, 18, 85, 26, 75, true);
    kso_line(c, 26, 75, 22, 73, true);
    kso_line(c, 22, 73, 35, 58, true);
    kso_line(c, 20, 86, 28, 76, true);
    kso_line(c, 28, 76, 24, 74, true);
    kso_line(c, 24, 74, 37, 59, true);
    kso_line(c, 18, 85, 20, 86, true);
    kso_line(c, 35, 58, 37, 59, true);

    kso_line(c, 46, 85, 38, 75, true);
    kso_line(c, 38, 75, 42, 73, true);
    kso_line(c, 42, 73, 29, 58, true);
    kso_line(c, 44, 86, 36, 76, true);
    kso_line(c, 36, 76, 40, 74, true);
    kso_line(c, 40, 74, 27, 59, true);
    kso_line(c, 46, 85, 44, 86, true);
    kso_line(c, 29, 58, 27, 59, true);

    /* Clear the center so the mask's negative-space face stays crisp. */
    kso_fill_rect(c, 23, 61, 18, 21, false);
    kso_blit_mask(c, 24, 63, 16, 18, &WH_SKULL_MASK[0][0], true);
}

static void wh_layer_number(kso_canvas_t *c, uint8_t layer) {
    char text[10] = {'L', 'A', 'Y', 'E', 'R', ' ', '\0', '\0', '\0', '\0'};
    char reverse[3];
    int digits = 0;
    int n = 6;

    do {
        reverse[digits++] = (char)('0' + layer % 10u);
        layer = (uint8_t)(layer / 10u);
    } while (layer != 0u);
    while (digits > 0) text[n++] = reverse[--digits];
    text[n] = '\0';

    kso_fill_rect(c, 11, 93, 42, 9, false);
    kso_draw_marquee_centered(c, 10, 44, 94, text, 0u, true);
}

static void wh_dotted_hline(kso_canvas_t *c, int x, int y, int w) {
    for (int i = 0; i < w; i += 2) kso_px(c, x + i, y, true);
}

static void wh_dotted_vline(kso_canvas_t *c, int x, int y, int h) {
    for (int i = 0; i < h; i += 2) kso_px(c, x, y + i, true);
}

static void wh_wax_seal(kso_canvas_t *c, int cx, int cy, bool active) {
    if (active) {
        /* Ribbon tails sit behind the filled wax disc. */
        kso_line(c, cx - 2, cy + 3, cx - 4, cy + 6, true);
        kso_line(c, cx - 1, cy + 3, cx - 2, cy + 6, true);
        kso_line(c, cx + 2, cy + 3, cx + 4, cy + 6, true);
        kso_line(c, cx + 1, cy + 3, cx + 2, cy + 6, true);
        kso_fill_circle(c, cx, cy, 4, true);
        wh_diamond(c, cx, cy, 2, false, false);
    } else {
        /* Sparse ring pixels are the 1-bit equivalent of a faint outline. */
        for (int dy = -4; dy <= 4; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                int d2 = dx * dx + dy * dy;
                if (d2 >= 9 && d2 <= 16 && ((dx + dy + 8) & 1) == 0) {
                    kso_px(c, cx + dx, cy + dy, true);
                }
            }
        }
        kso_px(c, cx - 3, cy + 5, true);
        kso_px(c, cx - 4, cy + 6, true);
        kso_px(c, cx + 3, cy + 5, true);
        kso_px(c, cx + 4, cy + 6, true);
    }
}

static void wh_seal_row(kso_canvas_t *c, int y, bool active, const char *label) {
    if (active) {
        kso_round_rect(c, 2, y, 60, 11, 2, true);
        kso_vline(c, 4, y + 3, 5, true);
        kso_vline(c, 60, y + 3, 5, true);
    } else {
        wh_dotted_hline(c, 5, y, 54);
        wh_dotted_hline(c, 5, y + 10, 54);
        wh_dotted_vline(c, 2, y + 3, 5);
        wh_dotted_vline(c, 61, y + 3, 5);
        kso_px(c, 3, y + 1, true);
        kso_px(c, 4, y + 2, true);
        kso_px(c, 60, y + 1, true);
        kso_px(c, 59, y + 2, true);
        kso_px(c, 3, y + 9, true);
        kso_px(c, 4, y + 8, true);
        kso_px(c, 60, y + 9, true);
        kso_px(c, 59, y + 8, true);
        kso_px(c, 4, y + 3, true);
        kso_px(c, 4, y + 7, true);
        kso_px(c, 60, y + 3, true);
        kso_px(c, 60, y + 7, true);
    }

    wh_wax_seal(c, 10, y + 4, active);
    kso_draw_text(c, 19, y + 2, label, true);
    wh_diamond(c, 56, y + 5, 2, active, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    wh_scroll_roll(c, 1);
    wh_scroll_roll(c, 118);
    kso_rect(c, 4, 9, 56, 110, true);
    wh_parchment_fibers(c);
    wh_filigree_border(c);

    kso_draw_text_centered(c, 32, 15, "PURITY", true);
    kso_draw_text_centered(c, 32, 25, "DECREE", true);
    {
        uint32_t ink_age = 0xFFFFFFFFu;
        wh_fresh_layer_ink(s, &ink_age);
        wh_proclamation(c, s, ink_age);
    }
    wh_skull_and_bolts(c);

    kso_hline(c, 17, 89, 13, true);
    kso_hline(c, 34, 89, 13, true);
    wh_diamond(c, 32, 89, 2, false, true);
    wh_layer_number(c, s->layer);
    kso_fill_rect(c, 14, 106, 36, 9, false);
    kso_draw_text_centered(c, 32, 107, "SEALED", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int sealed = 0;

    kso_draw_text_centered(c, 32, 2, "SEALS", true);
    kso_hline(c, 2, 5, 12, true);
    kso_hline(c, 50, 5, 12, true);
    wh_diamond(c, 15, 5, 1, false, true);
    wh_diamond(c, 48, 5, 1, false, true);
    kso_draw_text_centered(c, 32, 11, "MOD + LOCK", true);

    for (int i = 0; i < 8; i++) {
        uint8_t flags = i < 4 ? s->mods : s->locks;
        bool active = (flags & WH_SEAL_BITS[i]) != 0u;
        if (active) sealed++;
        wh_seal_row(c, 22 + i * 12, active, WH_SEAL_LABELS[i]);
    }

    char footer[11] = {
        (char)('0' + sealed), '/', '8', ' ',
        'S', 'E', 'A', 'L', 'E', 'D', '\0'
    };
    kso_draw_text_centered(c, 32, 121, footer, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
