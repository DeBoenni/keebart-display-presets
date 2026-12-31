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
 */
#include "oled_canvas.h"

#define ORNI_CLIMB_MS 700u
#define ORNI_TRACE_ROWS 33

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

/* Faster typing shortens both periods without any accumulated mutable state. */
static uint32_t travel_rate(const kso_state_t *s) {
    return 46u - (uint32_t)s->wpm * 30u / 255u;
}

static uint32_t wing_rate(const kso_state_t *s) {
    return 150u - (uint32_t)s->wpm * 70u / 255u;
}

/* Wrap-safe age check; the parabola peaks at 14 px after 350 ms. */
static int climb_at(const kso_state_t *s, uint32_t at_ms) {
    uint32_t age;
    if (s->last_press_ms == 0u) return 0;
    age = at_ms - s->last_press_ms;
    if (age >= ORNI_CLIMB_MS) return 0;
    return (int)(56u * age * (ORNI_CLIMB_MS - age) /
                 (ORNI_CLIMB_MS * ORNI_CLIMB_MS));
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
                (dx + dy) % 2 == 0) {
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
        x += kso_sin32(now_ms / 150u + i * 7u) * 9 / 127;
        y += kso_sin32(now_ms / 210u + i * 3u) * 2 / 127;
        if (kso_sin32(now_ms / 110u + i * 11u) > -110) {
            kso_px(c, x, y, true);
            kso_px(c, x + 1, y, true);
            if ((h & 3u) == 0u) kso_px(c, x + 2, y, true);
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

    kso_line(c, x + 3, y + 2, x - 3, y - 2, true);
    kso_line(c, x - 3, y - 2, x - 1, y + 4, true);
    kso_line(c, x - 3, y - 2, x + 1, y + 1, true);

    if (flap >= 0) {
        kso_line(c, x + 5, y + 2, x + 1, y - 4, true);
        kso_line(c, x + 1, y - 4, x - 4, y - 6, true);
        kso_line(c, x - 4, y - 6, x + 2, y + 1, true);
        kso_line(c, x + 10, y + 2, x + 13, y - 5, true);
        kso_line(c, x + 13, y - 5, x + 18, y - 7, true);
        kso_line(c, x + 18, y - 7, x + 14, y + 1, true);
    } else {
        kso_line(c, x + 5, y + 2, x + 1, y + 5, true);
        kso_line(c, x + 1, y + 5, x - 4, y + 8, true);
        kso_line(c, x - 4, y + 8, x + 2, y + 3, true);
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
    int mid_y = 52 - flap / 32;
    int tip_y = 52 - flap / 16;

    kso_line(c, 21, 52, 13, mid_y, true);
    kso_line(c, 13, mid_y, 5, tip_y, true);
    kso_line(c, 35, 52, 43, mid_y, true);
    kso_line(c, 43, mid_y, 51, tip_y, true);
    kso_line(c, 21, 55, 13, mid_y + 3, true);
    kso_line(c, 13, mid_y + 3, 5, tip_y + 3, true);
    kso_line(c, 35, 55, 43, mid_y + 3, true);
    kso_line(c, 43, mid_y + 3, 51, tip_y + 3, true);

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
    int altitude = 18 + kso_sin32(at_ms / 240u) * 8 / 127 +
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
        uint32_t past = s->now_ms - (uint32_t)(ORNI_TRACE_ROWS - 1 - row) * 80u;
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
    int x = -16 + (int)((s->now_ms / travel_rate(s)) % 96u);
    int y = 47 + kso_sin32(s->now_ms / 420u) * 4 / 127 - climb;
    const char *callsign = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 2, "ORNI", true);
    sky_dust(c, s->now_ms);
    low_sun(c, 45, 56, 15);
    dune_ridges(c);
    side_shadow(c, x + 8, climb);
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
