// Animation: always
/*
 * PoC 54 — "Ornithopter Patrol" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. Every frame is a pure function of the
 * state snapshot. WPM shortens the patrol and wingbeat periods; a key press
 * adds a 700 ms integer-parabola climb. All aircraft art is original geometry.
 *
 * Left:  a side-view twin-wing aircraft crosses a dithered setting sun, with
 *        two articulated wing poses, blowing dust, dune ridges and a long
 *        dashed ground shadow. The layer name is a clipped callsign.
 * Right: a front-view cockpit and twin-spar wing mechanism, four modifier
 *        control-surface tabs, a scrolling vertical altitude trace, WPM bars,
 *        and a clipped last-key radio caption.
 *
 * Motion: ease-out family with a parabolic hero arc. HERO: the press climb —
 * a 100 ms anticipation crouch (2 px dip), then a 600 ms integer parabola
 * (arc) peaking at 14 px, with the ground shadow settling one frame later
 * (follow-through). SUPPORT: the patrol crossing eases in/out per pass
 * (cross time quantized to 100 ms); wingbeats quantize to 100/200 ms.
 * STAGGER: the trailing spars and the far wing answer the leading wing
 * surfaces one 100 ms frame later (overlapping action across the grouped
 * wing mechanism, 100 ms total — well under the 500 ms cap). TEXTURE: sky
 * dust fades through a 4x4 Bayer dither; the sun's inner disc uses ordered
 * Bayer clearing instead of a checkerboard. All durations are multiples of
 * 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define ORNI_CLIMB_MS 700u
#define ORNI_TRACE_ROWS 33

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

/* t in [0,256] -> [0,256]: gentle start, fast end (exits). */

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

/* Original 16x6 side-view body, row-major MSB-first, two bytes per row. */
static const uint8_t SIDE_BODY[12] = {
    0x03u, 0xC0u,  /* ......####...... */
    0x0Fu, 0xF0u,  /* ....########.... */
    0x3Fu, 0xFEu,  /* ..#############. */
    0x7Fu, 0xFFu,  /* .############### */
    0x0Fu, 0xF8u,  /* ....#########... */
    0x03u, 0xE0u   /* ......#####..... */
};

/* Original 7x9 front-view fuselage and landing prongs, one byte per row. */
static const uint8_t FRONT_BODY[9] = {
    0x10u, 0x38u, 0x7Cu, 0xFEu, 0xFEu,
    0x7Cu, 0x38u, 0x28u, 0x44u
};

/* Faster typing shortens the wingbeat without any accumulated mutable
 * state. Quantized to 100 ms frames: 200 ms idle, 100 ms at speed. */
static uint32_t wing_rate(const kso_state_t *s) {
    return s->wpm > 120u ? 100u : 200u;
}

/* Wrap-safe age check. Anticipation: a 100 ms crouch (2 px dip) before the
 * climb; then a 600 ms integer parabola that peaks at 14 px (the hero arc). */
static int climb_at(const kso_state_t *s, uint32_t at_ms) {
    uint32_t age;
    uint32_t t;
    if (s->last_press_ms == 0u) return 0;
    age = at_ms - s->last_press_ms;
    if (age >= ORNI_CLIMB_MS) return 0;
    if (age < 100u) return -2; /* anticipation: crouch before the climb */
    t = age - 100u;
    return (int)(56u * t * (ORNI_CLIMB_MS - 100u - t) /
                 ((ORNI_CLIMB_MS - 100u) * (ORNI_CLIMB_MS - 100u)));
}

static void draw_wpm(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

/* A ringed, checker-cleared disc with a solid lower limb: a low desert sun. */
static void low_sun(kso_canvas_t *c, int cx, int cy, int r) {
    kso_fill_circle(c, cx, cy, r, true);
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dy >= r - 3) continue;
            if (dx * dx + dy * dy <= (r - 2) * (r - 2) &&
                BAYER4[((unsigned)(cy + dy) & 3u) * 4u +
                       ((unsigned)(cx + dx) & 3u)] < 8) {
                kso_px(c, cx + dx, cy + dy, false);
            }
        }
    }
}

/* Hash-placed motes drift on two sine phases, never on stored particle state. */
static void sky_dust(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 7u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = (int)((h >> 24) % 64u);
        int y = 16 + (int)((h >> 16) % 50u);
        x += kso_sin32(now_ms / 200u + i * 7u) * 9 / 127;
        y += kso_sin32(now_ms / 200u + i * 3u) * 2 / 127;
        /* TEXTURE: Bayer-dithered dust fade on a quantized sine. */
        {
            int level = (kso_sin32(now_ms / 100u + i * 11u) + 127) * 16 / 254;
            dither_px(c, x, y, level, true);
            dither_px(c, x + 1, y, level, true);
            if ((h & 3u) == 0u) dither_px(c, x + 2, y, level - 6, true);
        }
    }
}

/* Two original angular ridge lines and shorter leeward contour marks. */
static void dune_ridges(kso_canvas_t *c) {
    kso_line(c, 0, 86, 8, 80, true);
    kso_line(c, 8, 80, 16, 83, true);
    kso_line(c, 16, 83, 27, 74, true);
    kso_line(c, 27, 74, 36, 79, true);
    kso_line(c, 36, 79, 47, 72, true);
    kso_line(c, 47, 72, 56, 77, true);
    kso_line(c, 56, 77, 63, 74, true);

    kso_line(c, 0, 101, 10, 92, true);
    kso_line(c, 10, 92, 20, 95, true);
    kso_line(c, 20, 95, 32, 85, true);
    kso_line(c, 32, 85, 43, 90, true);
    kso_line(c, 43, 90, 53, 84, true);
    kso_line(c, 53, 84, 63, 89, true);

    kso_line(c, 4, 99, 12, 96, true);
    kso_line(c, 12, 96, 20, 99, true);
    kso_line(c, 27, 94, 33, 89, true);
    kso_line(c, 33, 89, 40, 93, true);
    kso_line(c, 46, 94, 53, 89, true);
    kso_line(c, 53, 89, 60, 93, true);
    kso_hline(c, 0, 103, 64, true);
}

/* The shadow stretches away from the sun and lengthens during a climb. */
static void side_shadow(kso_canvas_t *c, int center_x, int climb) {
    int len = 22 + climb;
    int start = center_x - len - 4;
    for (int i = 0; i < len; i++) {
        int x = start + i;
        int y = 96 + (i * i) / (len * 8);
        if ((i & 1) == 0) kso_px(c, x, y, true);
        if (i > len / 3 && i < (len * 2) / 3) kso_px(c, x, y + 1, true);
    }
}

/* Side view: two articulated wings share a hinge phase but have distinct poses. */
static void side_aircraft(kso_canvas_t *c, int x, int y, const kso_state_t *s) {
    int flap = kso_sin32(s->now_ms / wing_rate(s));
    /* STAGGER: the far wing answers the near wing one frame (100 ms) later
     * — overlapping action across the grouped wing pair. */
    uint32_t lag_ms = s->now_ms >= 100u ? s->now_ms - 100u : 0u;
    int flap_far = kso_sin32(lag_ms / wing_rate(s));
    bool near_up = flap >= 0;
    bool far_up = flap_far >= 0;

    kso_line(c, x + 3, y + 2, x - 3, y - 2, true);
    kso_line(c, x - 3, y - 2, x - 1, y + 4, true);
    kso_line(c, x - 3, y - 2, x + 1, y + 1, true);

    if (near_up) {
        kso_line(c, x + 5, y + 2, x + 1, y - 4, true);
        kso_line(c, x + 1, y - 4, x - 4, y - 6, true);
        kso_line(c, x - 4, y - 6, x + 2, y + 1, true);
    } else {
        kso_line(c, x + 5, y + 2, x + 1, y + 5, true);
        kso_line(c, x + 1, y + 5, x - 4, y + 8, true);
        kso_line(c, x - 4, y + 8, x + 2, y + 3, true);
    }
    if (far_up) {
        kso_line(c, x + 10, y + 2, x + 13, y - 5, true);
        kso_line(c, x + 13, y - 5, x + 18, y - 7, true);
        kso_line(c, x + 18, y - 7, x + 14, y + 1, true);
    } else {
        kso_line(c, x + 10, y + 2, x + 13, y + 5, true);
        kso_line(c, x + 13, y + 5, x + 18, y + 8, true);
        kso_line(c, x + 18, y + 8, x + 14, y + 3, true);
    }

    kso_blit_mask(c, x, y, 16, 6, SIDE_BODY, true);
    kso_px(c, x + 11, y + 2, false);
    kso_px(c, x + 12, y + 2, false);
    kso_px(c, x + 11, y + 3, false);
}

/* Front view: paired leading/trailing spars make the wing mechanism explicit. */
static void front_aircraft(kso_canvas_t *c, const kso_state_t *s) {
    int flap = kso_sin32(s->now_ms / wing_rate(s));
    /* STAGGER: the trailing spars answer the leading spars one frame
     * (100 ms) later — overlapping action across the grouped wing
     * mechanism (100 ms total, well under the 500 ms cap). */
    uint32_t lag_ms = s->now_ms >= 100u ? s->now_ms - 100u : 0u;
    int flap_lag = kso_sin32(lag_ms / wing_rate(s));
    int mid_y = 52 - flap / 32;
    int tip_y = 52 - flap / 16;
    int mid_y_lag = 52 - flap_lag / 32;
    int tip_y_lag = 52 - flap_lag / 16;

    kso_line(c, 21, 52, 13, mid_y, true);
    kso_line(c, 13, mid_y, 5, tip_y, true);
    kso_line(c, 35, 52, 43, mid_y, true);
    kso_line(c, 43, mid_y, 51, tip_y, true);
    kso_line(c, 21, 55, 13, mid_y_lag + 3, true);
    kso_line(c, 13, mid_y_lag + 3, 5, tip_y_lag + 3, true);
    kso_line(c, 35, 55, 43, mid_y_lag + 3, true);
    kso_line(c, 43, mid_y_lag + 3, 51, tip_y_lag + 3, true);

    kso_fill_circle(c, 21, 52, 2, true);
    kso_fill_circle(c, 35, 52, 2, true);
    kso_px(c, 21, 52, false);
    kso_px(c, 35, 52, false);

    kso_round_rect(c, 19, 39, 18, 27, 5, true);
    kso_vline(c, 28, 39, 27, true);
    kso_hline(c, 19, 52, 18, true);
    kso_blit_mask(c, 25, 45, 7, 9, FRONT_BODY, true);
    kso_hline(c, 27, 47, 3, false);
}

/* Held modifiers deflect and fill their corresponding control-surface tabs. */
static void control_tab(kso_canvas_t *c, int x, int y, bool active, char label) {
    int tab_y = active ? y - 3 : y;
    kso_line(c, x + 5, y - 8, x + 5, tab_y, true);
    if (active) {
        kso_fill_rect(c, x, tab_y, 10, 7, true);
        kso_draw_char(c, x + 3, tab_y, label, false);
    } else {
        kso_rect(c, x, tab_y, 10, 7, true);
        kso_draw_char(c, x + 3, tab_y, label, true);
    }
}

static int altitude_at(const kso_state_t *s, uint32_t at_ms) {
    int altitude = 18 + kso_sin32(at_ms / 200u) * 8 / 127 +
                   climb_at(s, at_ms) * 2 + (int)s->wpm / 20;
    if (altitude < 0) altitude = 0;
    if (altitude > 64) altitude = 64;
    return altitude;
}

/* Time runs down the strip; altitude deflects the trace across its 7 px width. */
static void altitude_trace(kso_canvas_t *c, const kso_state_t *s) {
    int prev_x = 0;
    int prev_y = 0;
    kso_vline(c, 54, 23, 67, true);
    for (int y = 24; y <= 88; y += 16) kso_hline(c, 52, y, 3, true);

    for (int row = 0; row < ORNI_TRACE_ROWS; row++) {
        int y = 24 + row * 2;
        uint32_t past = s->now_ms - (uint32_t)(ORNI_TRACE_ROWS - 1 - row) * 100u;
        int altitude = altitude_at(s, past);
        int x = 56 + altitude * 7 / 64;
        if (row == 0) kso_px(c, x, y, true);
        else kso_line(c, prev_x, prev_y, x, y, true);
        prev_x = x;
        prev_y = y;
    }
    kso_fill_circle(c, prev_x, prev_y, 1, true);
}

static void wpm_bars(kso_canvas_t *c, int x, int base_y, uint8_t wpm) {
    int level = (int)(((uint32_t)wpm * 16u + 127u) / 255u);
    for (int i = 0; i < 16; i++) {
        int h = 2 + (i * 5) % 9;
        if (i < level) kso_fill_rect(c, x + i * 3, base_y - h, 2, h, true);
        else kso_px(c, x + i * 3, base_y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int climb = climb_at(s, s->now_ms);
    uint32_t cross_ms = 4500u - (uint32_t)(s->wpm / 8u) * 100u;
    const char *callsign = s->layer_name[0] ? s->layer_name : "BASE";
    int t;
    int x;
    int y = 47 + kso_sin32(s->now_ms / 400u) * 4 / 127 - climb;
    /* Ease-in-out per crossing: the patrol accelerates out and settles in
     * instead of sliding at constant speed. Cross time is 100 ms-quantized. */
    if (cross_ms < 1500u) cross_ms = 1500u;
    t = ease_in_out(progress256(s->now_ms % cross_ms, cross_ms));
    x = -16 + t * 96 / 256;

    kso_draw_text_centered(c, 32, 2, "ORNI", true);
    sky_dust(c, s->now_ms);
    low_sun(c, 45, 56, 15);
    dune_ridges(c);
    /* Follow-through: the ground shadow settles one frame after the ship. */
    side_shadow(c, x + 8, climb_at(s, s->now_ms >= 100u ? s->now_ms - 100u : 0u));
    side_aircraft(c, x, y, s);

    kso_hline(c, 0, 107, 64, true);
    kso_draw_text_centered(c, 32, 109, "CALLSIGN", true);
    kso_draw_marquee_centered(c, 2, 60, 120, callsign, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *key = s->last_key[0] ? s->last_key : "---";

    kso_draw_text_centered(c, 32, 2, "WINGCTRL", true);
    kso_draw_text(c, 2, 12, "WPM", true);
    draw_wpm(c, 26, 12, s->wpm);
    kso_draw_text(c, 46, 12, "ALT", true);

    altitude_trace(c, s);
    front_aircraft(c, s);
    control_tab(c, 2, 80, (s->mods & KSO_MOD_CTRL) != 0u, 'C');
    control_tab(c, 14, 80, (s->mods & KSO_MOD_SHIFT) != 0u, 'S');
    control_tab(c, 26, 80, (s->mods & KSO_MOD_ALT) != 0u, 'A');
    control_tab(c, 38, 80, (s->mods & KSO_MOD_GUI) != 0u, 'G');
    wpm_bars(c, 2, 101, s->wpm);

    kso_hline(c, 0, 107, 64, true);
    kso_draw_text_centered(c, 32, 109, "RADIO KEY", true);
    kso_draw_marquee_centered(c, 2, 60, 120, key, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
