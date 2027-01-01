// Animation: balanced
/*
 * PoC 7 — "Layer Elevator" (OLED 64x128, Sofle Choc Pro).
 *
 * The layer stack is an eight-floor elevator shaft. The active layer is a
 * filled cab, neighboring layers are outlined floors, and the cab snaps to
 * the current floor because no previous-layer state is available. A
 * floor-to-floor travel arrow keeps both halves moving in balanced mode.
 *
 * Left:  numbered shaft with the active cab, travel arrow, and large layer
 *        digits. Right: current-floor indicator beside modifier/lock lamps,
 *        an active-layer name marquee, and an eight-button floor directory.
 *
 * Motion: easing family is symmetric (ease_in_out) for the arrow glide,
 * decelerate (ease_out) for ping ignition, accelerate (ease_in) for ping
 * decay. HERO = the travel arrow on each rail: a 1200 ms floor-to-floor
 * cycle with a 100 ms anticipation dip against the travel direction, a
 * 500 ms ease-in-out glide, and a 600 ms hold at each floor (the floors
 * ping-pong 0..7..0 so the marker never wraps across the shaft).
 * SUPPORT = the active cab, floor numbers, lamps, layer-name marquee
 * (status marquee, linear by design). TEXTURE = dithered "arriving" pings
 * that radiate from the active floor through the shaft rows and the
 * directory buttons: each ping ignites ease-out over 100 ms and decays
 * ease-in over 100 ms on a 600 ms cycle, staggered 100 ms per floor of
 * distance from the active floor (distance-based stagger, capped at
 * 500 ms). All beats are multiples of 100 ms; the arrow glide is the one
 * wow moment.
 */
#include "oled_canvas.h"

#define FLOOR_COUNT 8
#define FLOOR_BASE_MAX 248u

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: ignitions */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: decays, exits */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: glides */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Keep the active floor near the middle of an eight-floor window. */
static uint8_t floor_base(uint8_t layer) {
    uint8_t base = layer > 3u ? (uint8_t)(layer - 3u) : 0u;
    if (base > FLOOR_BASE_MAX) base = (uint8_t)FLOOR_BASE_MAX;
    return base;
}

/* Floor visited at a given cycle count: ping-pongs 0..7..0 (period 14) so
   the travel marker never wraps from the top floor to the bottom. */
static int floor_at(uint32_t visit) {
    uint32_t p = visit % 14u;
    return (int)(p < 8u ? p : 14u - p);
}

/* Format 0..255 without leading zeroes; return the first digit's index. */
static int format_u8(char buf[4], uint8_t value) {
    int i = 3;
    buf[i--] = '\0';
    do {
        buf[i--] = (char)('0' + value % 10u);
        value = (uint8_t)(value / 10u);
    } while (value != 0u);
    return i + 1;
}

static void draw_floor_number(kso_canvas_t *c, int cx, int y,
                              uint8_t value, bool on) {
    char buf[4];
    int start = format_u8(buf, value);
    kso_draw_text_centered(c, cx, y, buf + start, on);
}

/* Scale the crisp 5x7 digits without introducing floating-point math. */
static void draw_scaled_u8(kso_canvas_t *c, int cx, int y,
                           uint8_t value, int scale, bool on) {
    char buf[4];
    int start = format_u8(buf, value);
    int len = 3 - start;
    int x = cx - ((len * 6 - 1) * scale) / 2;

    for (int i = 0; i < len; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)buf[start + i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * scale, y + row * scale,
                                  scale, scale, on);
                }
            }
        }
        x += 6 * scale;
    }
}

/* Vertical travel rail with an eased floor-to-floor marker (HERO). Each
   1200 ms cycle visits the next floor: 100 ms anticipation dip against the
   travel direction, 500 ms ease-in-out glide, 600 ms hold at the floor.
   `phase` staggers this rail from the other one, in 100 ms units. */
static void travel_arrow(kso_canvas_t *c, int x, int top, int bottom,
                         uint32_t now_ms, uint32_t phase) {
    int span = bottom - top - 10;
    uint32_t t = now_ms + phase * 100u;
    uint32_t visit = t / 1200u;
    uint32_t cyc = t % 1200u;
    int from = floor_at(visit);
    int to = floor_at(visit + 1u);
    int y_from = top + 5 + from * span / 7;
    int y_to = top + 5 + to * span / 7;
    int y;
    if (cyc < 100u) {
        y = y_from + (to > from ? -1 : 1);       /* anticipation counter-move */
    } else if (cyc < 600u) {
        int e = ease_in_out((int)((cyc - 100u) * 256u / 500u));
        y = y_from + ((y_to - y_from) * e) / 256; /* eased glide */
    } else {
        y = y_to;                                 /* hold at the floor */
    }

    kso_vline(c, x, top + 3, bottom - top - 6, true);
    kso_line(c, x, top, x - 2, top + 3, true);
    kso_line(c, x, top, x + 2, top + 3, true);
    kso_line(c, x, bottom, x - 2, bottom - 3, true);
    kso_line(c, x, bottom, x + 2, bottom - 3, true);

    kso_fill_rect(c, x - 2, y - 1, 5, 3, true);
    kso_px(c, x - 3, y, true);
    kso_px(c, x + 3, y, true);
}

/* Dithered "arriving" ping inside a rect (TEXTURE): ignites ease-out over
   100 ms, decays ease-in over 100 ms, on a 600 ms cycle. `delay_ms`
   staggers the ping — 100 ms per floor of distance from the active floor,
   capped at 500 ms by the caller. */
static void ping_rect(kso_canvas_t *c, int x, int y, int w, int h,
                      uint32_t now_ms, uint32_t delay_ms) {
    uint32_t local = (now_ms - delay_ms) % 600u;
    int density;
    if (local < 100u) {
        density = (ease_out((int)(local * 256u / 100u)) * 8) / 256;
    } else if (local < 200u) {
        density = ((256 - ease_in((int)((local - 100u) * 256u / 100u))) * 8) / 256;
    } else {
        return;
    }
    for (int j = 1; j < h - 1; j++) {
        for (int i = 1; i < w - 1; i++) {
            if (dither_px(x + i, y + j, density)) kso_px(c, x + i, y + j, true);
        }
    }
}

/* Distance in floors from the active layer, capped at 5 (500 ms stagger). */
static uint32_t floor_delay(uint8_t floor_no, uint8_t layer) {
    int dist = floor_no > layer ? (int)(floor_no - layer) : (int)(layer - floor_no);
    if (dist > 5) dist = 5;
    return (uint32_t)dist * 100u;
}

static void status_lamp(kso_canvas_t *c, int x, int y,
                        bool active, const char *label) {
    if (active) {
        kso_fill_round_rect(c, x, y, 13, 9, 2, true);
        kso_draw_text_centered(c, x + 6, y + 1, label, false);
    } else {
        kso_round_rect(c, x, y, 13, 9, 2, true);
        kso_draw_text_centered(c, x + 6, y + 1, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t base = floor_base(s->layer);

    kso_draw_text_centered(c, 32, 1, "LAYER LIFT", true);
    kso_rect(c, 14, 11, 36, 76, true);

    /* Highest floor at the top; the active floor is a filled, inverted cab.
       Outlined floors carry a dithered ping radiating from the active one. */
    for (int row = 0; row < FLOOR_COUNT; row++) {
        uint8_t floor_no = (uint8_t)(base + (FLOOR_COUNT - 1 - row));
        int y = 13 + row * 9;
        bool active = floor_no == s->layer;
        if (active) {
            kso_fill_round_rect(c, 17, y, 30, 9, 2, true);
        } else {
            kso_round_rect(c, 17, y, 30, 9, 2, true);
            ping_rect(c, 17, y, 30, 9, s->now_ms, floor_delay(floor_no, s->layer));
        }
        draw_floor_number(c, 32, y + 1, floor_no, !active);
    }

    travel_arrow(c, 57, 13, 84, s->now_ms, 0u);

    kso_hline(c, 2, 88, 60, true);
    kso_draw_text_centered(c, 32, 90, "CURRENT", true);
    int scale = s->layer < 100u ? 4 : 3;
    draw_scaled_u8(c, 32, 126 - 7 * scale, s->layer, scale, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t base = floor_base(s->layer);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 2, "DIRECTORY", true);

    /* Current-floor cab, with all modifier and lock lamps beside it. */
    kso_fill_round_rect(c, 1, 12, 26, 41, 3, true);
    kso_draw_text_centered(c, 14, 16, "FLR", false);
    int scale = s->layer < 10u ? 3 : (s->layer < 100u ? 2 : 1);
    draw_scaled_u8(c, 14, 36 - (7 * scale) / 2, s->layer, scale, false);
    travel_arrow(c, 30, 15, 49, s->now_ms, 8u);   /* staggered 800 ms */

    status_lamp(c, 35, 14, (s->mods & KSO_MOD_CTRL) != 0, "CT");
    status_lamp(c, 35, 23, (s->mods & KSO_MOD_SHIFT) != 0, "SH");
    status_lamp(c, 35, 32, (s->mods & KSO_MOD_ALT) != 0, "AL");
    status_lamp(c, 35, 41, (s->mods & KSO_MOD_GUI) != 0, "GU");
    status_lamp(c, 50, 14, (s->locks & KSO_LOCK_NUM) != 0, "NU");
    status_lamp(c, 50, 23, (s->locks & KSO_LOCK_CAPS) != 0, "CA");
    status_lamp(c, 50, 32, (s->locks & KSO_LOCK_SCROLL) != 0, "SC");
    status_lamp(c, 50, 41, (s->locks & KSO_LOCK_CAPS_WORD) != 0, "CW");

    kso_draw_text_centered(c, 32, 55, "LAYER NAME", true);
    kso_rect(c, 2, 64, 60, 17, true);
    kso_draw_marquee_centered(c, 4, 56, 69, lname, s->now_ms, true);

    /* Two-column directory for the same eight-floor window as the shaft,
       with the same radiating pings as the shaft rows. */
    kso_draw_text_centered(c, 32, 82, "FLOORS", true);
    for (int i = 0; i < FLOOR_COUNT; i++) {
        uint8_t floor_no = (uint8_t)(base + i);
        int x = (i & 1) == 0 ? 2 : 33;
        int y = 91 + (i / 2) * 9;
        bool active = floor_no == s->layer;
        if (active) {
            kso_fill_round_rect(c, x, y, 29, 9, 2, true);
        } else {
            kso_round_rect(c, x, y, 29, 9, 2, true);
            ping_rect(c, x, y, 29, 9, s->now_ms, floor_delay(floor_no, s->layer));
        }
        draw_floor_number(c, x + 14, y + 1, floor_no, !active);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
