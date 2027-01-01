// Animation: events
/*
 * PoC 54 — "Cockpit Status" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraw only when a key or status field changes. Every pixel is
 * a pure function of the state snapshot; there is no retained mutation, heap,
 * clock-driven animation, or device access. All artwork is original geometric
 * pixel art, using the space-opera cockpit trope rather than a copied sprite.
 *
 * Left:  throttle quadrant. A vertical lever and six engine glow bars track
 *        WPM (clamped to 120 for the gauge); LASR/SHLD/ENG/HYP toggles are
 *        lit by Ctrl/Shift/Alt/Gui respectively.
 * Right: nav computer. layer_name is the boxed star-system readout and layer
 *        is the route number. CAPS/NUM lamps report MALFUNCTION/HYPERDRIVE,
 *        last_key fills INPUT, and a six-digit odometer combines both halves'
 *        press counters. Long readouts use a zero-time marquee (static clip).
 *
 * Motion: ease-out on the throttle lever (decelerates into each WPM detent)
 * and on engine bar ignition (staggered 100ms per bar, bottom-up). Hero =
 * throttle lever throw on WPM change. Support = engine glow bars (Bayer-
 * dithered fade-in over 200ms). Texture = static panel labels (no motion).
 * Toggle switches get 100ms anticipation: the knob dips 1px before throwing.
 * All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define CK_MAX_WPM     120u
#define CK_ENGINE_BARS 6
#define CK_ODO_MOD     1000000u
#define CK_BAR_STAGGER_MS 100u
#define CK_GLOW_FADE_MS  200u
#define CK_TOGGLE_ANTIC_MS 100u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Bayer-dithered fill: opacity 0..16 simulates gray on the 1-bit panel. */
static void dither_fill(kso_canvas_t *c, int x, int y, int w, int h, int opacity) {
    if (opacity <= 0) return;
    if (opacity >= 16) { kso_fill_rect(c, x, y, w, h, true); return; }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if ((int)BAYER4[((y + j) & 3) * 4 + ((x + i) & 3)] < opacity)
                kso_px(c, x + i, y + j, true);
}

static const uint8_t CK_MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char CK_SWITCH_LABELS[4][5] = {
    "LASR", "SHLD", "ENG", "HYP"
};

/* Original 16x9 delta nav marker, row-major MSB-first 1bpp. */
static const uint8_t CK_NAV_CRAFT[18] = {
    0x01, 0x80, /* .......##....... */
    0x03, 0xC0, /* ......####...... */
    0x07, 0xE0, /* .....######..... */
    0x0F, 0xF0, /* ....########.... */
    0x1F, 0xF8, /* ...##########... */
    0x3D, 0xBC, /* ..####.##.####.. */
    0x73, 0xCE, /* .###..####..###. */
    0xC3, 0xC3, /* ##....####....## */
    0x01, 0x80  /* .......##....... */
};

/* Deterministic glow placement; no random or mutable state is retained. */
static uint8_t ck_hash8(uint32_t n) {
    return (uint8_t)((n * 2654435761u + 97u) >> 24);
}

static uint8_t ck_clamp_wpm(uint8_t wpm) {
    return wpm > (uint8_t)CK_MAX_WPM ? (uint8_t)CK_MAX_WPM : wpm;
}

/* Decimal without leading zeroes; four bytes suffice for any uint8_t. */
static void ck_format_u8(char buf[4], uint8_t value) {
    int i = 0;
    if (value >= 100u) buf[i++] = (char)('0' + value / 100u);
    if (value >= 10u) buf[i++] = (char)('0' + (value / 10u) % 10u);
    buf[i++] = (char)('0' + value % 10u);
    buf[i] = '\0';
}

static void ck_draw_u8(kso_canvas_t *c, int x, int y, uint8_t value) {
    char buf[4];
    ck_format_u8(buf, value);
    kso_draw_text(c, x, y, buf, true);
}

/* Six digits, including leading zeroes, with a defined million-count wrap. */
static void ck_format_odometer(char buf[7], uint32_t value) {
    buf[6] = '\0';
    for (int i = 5; i >= 0; i--) {
        buf[i] = (char)('0' + value % 10u);
        value /= 10u;
    }
}

static uint32_t ck_combined_presses(const kso_state_t *s) {
    /* Reduce before adding so even extreme uint32 counters cannot overflow. */
    return ((s->left_presses % CK_ODO_MOD) +
            (s->right_presses % CK_ODO_MOD)) % CK_ODO_MOD;
}

static void ck_draw_engine(kso_canvas_t *c, uint8_t wpm, uint32_t press_age) {
    uint32_t level_wpm = ck_clamp_wpm(wpm);
    int level = (int)((level_wpm * CK_ENGINE_BARS + CK_MAX_WPM - 1u) /
                      CK_MAX_WPM);

    /* Bars fill bottom-up; on a fresh press each bar ignites 100ms after the
     * one below (stagger) with a 200ms Bayer fade-in, then holds solid. */
    for (int i = 0; i < CK_ENGINE_BARS; i++) {
        int y = 60 - i * 7;
        kso_rect(c, 39, y, 20, 4, true);
        if (i < level) {
            uint32_t bar_start = (uint32_t)i * CK_BAR_STAGGER_MS;
            int opacity = 16;
            if (press_age < bar_start + CK_GLOW_FADE_MS) {
                opacity = press_age > bar_start
                    ? (int)((press_age - bar_start) * 16u / CK_GLOW_FADE_MS)
                    : 0;
            }
            uint8_t h = ck_hash8((uint32_t)i * 31u + level_wpm * 17u);
            dither_fill(c, 40, y + 1, 18, 2, opacity);
            kso_px(c, 36, y + 1, opacity > 8);
            kso_px(c, 61, y + 2, opacity > 8);
            kso_px(c, 37 + (int)(h & 1u),
                   y + (int)((h >> 1) & 1u), opacity > 12);
        }
    }
}

static void ck_draw_throttle(kso_canvas_t *c, uint8_t wpm, uint32_t press_age) {
    uint8_t gauge_wpm = ck_clamp_wpm(wpm);
    int lever_y = 62 - (int)((uint32_t)gauge_wpm * 36u / CK_MAX_WPM);

    /* Anticipation: on a fresh press the grip dips 1px for 100ms, then eases
     * back into its detent over 200ms (ease-out settle). */
    if (press_age < CK_TOGGLE_ANTIC_MS) {
        lever_y += 1;
    } else if (press_age < CK_TOGGLE_ANTIC_MS + 200u) {
        int t = (int)((press_age - CK_TOGGLE_ANTIC_MS) * 256u / 200u);
        lever_y += (256 - ease_out(t)) / 256;
    }

    kso_vline(c, 20, 25, 42, true);
    for (int i = 0; i < 5; i++) {
        int y = 25 + i * 10;
        kso_hline(c, 17, y, 7, true);
    }
    kso_draw_text(c, 2, 25, "HI", true);
    kso_draw_text(c, 2, 61, "LO", true);

    /* The grip moves from the lower detent to the upper detent with WPM. */
    kso_fill_round_rect(c, 13, lever_y, 14, 7, 2, true);
    kso_fill_rect(c, 16, lever_y + 2, 8, 3, false);
    kso_hline(c, 27, lever_y + 3, 8, true);
    ck_draw_engine(c, wpm, press_age);
}

static void ck_draw_toggle(kso_canvas_t *c, int x, int y,
                           const char *label, bool active, uint32_t press_age) {
    /* Anticipation: knob dips 1px for 100ms after any press, then settles. */
    int dip = (press_age < CK_TOGGLE_ANTIC_MS) ? 1 : 0;
    kso_draw_text_centered(c, x + 14, y, label, true);
    kso_round_rect(c, x + 5, y + 11 + dip, 20, 7, 2, true);
    if (active) {
        /* A filled track, right-hand dark knob, and lamp mean ON. */
        kso_fill_rect(c, x + 6, y + 12 + dip, 18, 5, true);
        kso_fill_rect(c, x + 17, y + 12 + dip, 6, 5, false);
        kso_fill_circle(c, x + 2, y + 14 + dip, 2, true);
    } else {
        kso_fill_rect(c, x + 7, y + 12 + dip, 6, 5, true);
        kso_rect(c, x + 1, y + 12 + dip, 4, 4, true);
    }
}

static void ck_draw_warning(kso_canvas_t *c, int y, const char *label,
                            bool active, const char *warning,
                            const char *ok_text) {
    if (active) {
        kso_fill_circle(c, 5, y + 3, 3, true);
        kso_px(c, 5, y - 1, true);
        kso_px(c, 0, y + 3, true);
        kso_px(c, 10, y + 3, true);
    } else {
        kso_rect(c, 2, y + 1, 7, 7, true);
    }
    kso_draw_text(c, 12, y, label, true);
    kso_draw_text_centered(c, 32, y + 9, active ? warning : ok_text, true);
}

static void ck_draw_odometer(kso_canvas_t *c, uint32_t total) {
    char digits[7];
    ck_format_odometer(digits, total);
    kso_draw_text(c, 2, 117, "ODO", true);
    for (int i = 0; i < 6; i++) {
        int x = 20 + i * 7;
        char digit[2] = {digits[i], '\0'};
        kso_rect(c, x, 114, 6, 14, true);
        kso_draw_text(c, x + 1, 117, digit, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t press_age = s->last_press_ms != 0u
        ? s->now_ms - s->last_press_ms : UINT32_MAX;

    kso_draw_text_centered(c, 32, 2, "THROTTLE", true);
    kso_hline(c, 2, 11, 60, true);
    kso_draw_text(c, 2, 15, "THR", true);
    kso_draw_text_centered(c, 45, 15, "ENGINE", true);
    ck_draw_throttle(c, s->wpm, press_age);

    kso_draw_text(c, 2, 71, "WPM", true);
    ck_draw_u8(c, 44, 71, s->wpm);
    kso_hline(c, 2, 80, 60, true);

    for (int i = 0; i < 4; i++) {
        int x = 2 + (i & 1) * 32;
        int y = 84 + (i >> 1) * 20;
        bool active = (s->mods & CK_MOD_BITS[i]) != 0;
        ck_draw_toggle(c, x, y, CK_SWITCH_LABELS[i], active, press_age);
    }
    kso_hline(c, 2, 125, 60, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *system = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "-";
    bool caps = (s->locks & KSO_LOCK_CAPS) != 0;
    bool num = (s->locks & KSO_LOCK_NUM) != 0;

    kso_draw_text_centered(c, 32, 2, "NAV COMP", true);
    kso_hline(c, 2, 11, 60, true);
    kso_draw_text_centered(c, 32, 14, "STAR SYS", true);
    kso_rect(c, 2, 22, 60, 18, true);
    kso_draw_marquee_centered(c, 5, 54, 27, system, 0u, true);

    kso_draw_text(c, 2, 42, "LYR", true);
    ck_draw_u8(c, 22, 42, s->layer);
    kso_blit_mask(c, 44, 41, 16, 9, CK_NAV_CRAFT, true);
    kso_hline(c, 2, 52, 60, true);

    ck_draw_warning(c, 55, "CAPS", caps, "MALFUNCTION", "CAPS OK");
    ck_draw_warning(c, 75, "NUM", num, "HYPERDRIVE", "NUM OK");

    kso_draw_text(c, 2, 92, "INPUT", true);
    kso_rect(c, 2, 100, 60, 13, true);
    kso_draw_marquee_centered(c, 5, 54, 103, key, 0u, true);
    ck_draw_odometer(c, ck_combined_presses(s));
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
