// Animation: balanced
/*
 * PoC 54 — "Sietch Cistern" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after 60 s.
 * Every pixel is derived from the state snapshot and now_ms; no simulation
 * state is retained. Recent presses open the sluices and advance the flow,
 * WPM controls droplet count and speed, and idle time slowly lowers the reserve.
 *
 * Left:  an original desert surface with two tiny robed inhabitants, drifting
 *        sand, and a cutaway of rectangular tunnels. Bright droplets follow
 *        fixed orthogonal routes through junctions and layer-selected gates.
 * Right: a large angular-braced reservoir cross-section with a waveswept
 *        waterline, sparse water hatching, bubbles, and inlet/outlet pipes.
 *        Layer/modifier cells show sluice controls, lock cells drive an alarm,
 *        and separate L/R rows report the full press totals.
 *
 * All artwork is original geometric pixel art, not a copied sprite or logo.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 * - Easing family: decelerate. Sluice irises open and the reservoir surge
 *   rise on ease_out; the bubble rise-trail fades on ease_in; sluice irises
 *   close on a symmetric ease_in_out. Linear motion remains only on
 *   continuous loops (droplet flow, walker pace, drifting motes), which the
 *   spec allows for ambient loops.
 * - Layers: HERO left = the walker: 100ms anticipation dip then a 400ms
 *   parabolic arc on each press (the sentry holds still as anchor). HERO
 *   right = the reservoir surge: the waterline dips 1px for 100ms
 *   (anticipation) then rises on a 400ms ease_out. SUPPORT = sluice irises
 *   that ease open in a 100ms-staggered sequence (gate 1 trails gate 0) and
 *   close symmetrically, hatch rows wetting in a 100ms-staggered Bayer
 *   ripple capped at 500ms, and bubble rise-trails that fade for 200ms
 *   after the surge lands (follow-through). TEXTURE = droplet flow, sky
 *   motes, sand drift, waterline sine, bubbles.
 * - Timing: every duration and phase divisor is a multiple of 100ms
 *   (100/200/400/500/600/1500/1700/2000ms; flow steps from a quantized
 *   table). Binary on/off transitions (gate sparkle, alarm) became Bayer
 *   dithered pulses.
 */
#include "oled_canvas.h"

#define DC_ARRAY_COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
#define DC_WATER_BOTTOM 79
#define DC_WATER_RANGE 50

/* --- Motion toolkit (see docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer matrix: a pixel is on when BAYER4[(y&3)*4+(x&3)] < level. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither "opacity" test, level 0..16 (16 = fully on). */
static bool dither_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < (uint8_t)level;
}

static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    kso_px(c, x, y, dither_hit(x, y, level));
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return ease_in(t * 2) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Elapsed ms -> fixed-point progress [0,256] over duration_ms. */
static int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

typedef struct {
    int8_t x;
    int8_t y;
} dc_point_t;

/* Closed serpentine main tunnel and a smaller central rectangular loop. */
static const dc_point_t DC_MAIN_PATH[] = {
    {9, 47}, {53, 47}, {53, 66}, {19, 66}, {19, 87},
    {53, 87}, {53, 103}, {9, 103}, {9, 47}
};
static const dc_point_t DC_LOOP_PATH[] = {
    {32, 72}, {46, 72}, {46, 81}, {32, 81}, {32, 72}
};
static const dc_point_t DC_INLET_PATH[] = {
    {2, 19}, {2, 52}, {10, 52}
};
static const dc_point_t DC_OUTLET_PATH[] = {
    {53, 60}, {61, 60}, {61, 79}
};

/* Original 3-pixel droplets and 5x7 robed inhabitant frames, MSB-first. */
static const uint8_t DC_DROP[5] = {
    0x40u, /* .#. */
    0x40u, /* .#. */
    0xE0u, /* ### */
    0xE0u, /* ### */
    0x40u  /* .#. */
};
static const uint8_t DC_PIPE_DROP[3] = {
    0x40u, /* .#. */
    0xE0u, /* ### */
    0x40u  /* .#. */
};
static const uint8_t DC_INHABITANT_A[7] = {
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0xF8u, /* ##### */
    0x20u, /* ..#.. */
    0x50u  /* .#.#. */
};
static const uint8_t DC_INHABITANT_B[7] = {
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0x20u, /* ..#.. */
    0x70u, /* .###. */
    0xF8u, /* ##### */
    0x20u, /* ..#.. */
    0xA0u  /* #.#.. */
};

/* Flow step per energy level — every entry a multiple of 100ms. */
static const uint32_t DC_FLOW_STEPS[9] = {
    600u, 500u, 400u, 400u, 300u, 300u, 200u, 200u, 100u
};

static uint32_t dc_hash(uint32_t i, uint32_t salt) {
    return (i * 2654435761u + 97u + salt) >> 24;
}

static uint32_t dc_press_total(const kso_state_t *s) {
    return s->left_presses + s->right_presses;
}

/* Unsigned subtraction keeps recent-press timing wrap-safe. */
static uint32_t dc_press_age(const kso_state_t *s) {
    return s->now_ms - s->last_press_ms;
}

static bool dc_recent_press(const kso_state_t *s) {
    return s->last_press_ms != 0u && dc_press_age(s) < 1500u;
}

/* Sluice iris position 0..256 (0 closed, 256 open). A press eases both
 * gates open in a 100ms-staggered sequence (gate 1 trails gate 0 by one
 * frame); modifiers hold their gate fully open with no animation; when
 * the press window expires the iris closes on a symmetric ease_in_out. */
static int dc_gate_amount(const kso_state_t *s, int gate) {
    if (gate == 0) {
        if ((s->mods & (KSO_MOD_CTRL | KSO_MOD_ALT)) != 0) return 256;
    } else if ((s->mods & (KSO_MOD_SHIFT | KSO_MOD_GUI)) != 0) {
        return 256;
    }
    if (s->last_press_ms == 0u) return 0;
    uint32_t age = dc_press_age(s);
    uint32_t delay = (uint32_t)gate * 100u;  /* 1-frame stagger */
    if (age < delay) return 0;
    uint32_t t = age - delay;
    if (t < 200u) return ease_out(progress256(t, 200u));
    if (t < 1500u) return 256;
    if (t < 1700u) return 256 - ease_in_out(progress256(t - 1500u, 200u));
    return 0;
}

/* Bounded 0..8 intensity keeps all flow divisors and geometry small. */
static int dc_flow_intensity(const kso_state_t *s) {
    int energy = (int)(s->wpm / 16u);
    if (dc_recent_press(s)) energy += 2;
    if (energy > 8) energy = 8;
    return energy;
}

static uint32_t dc_flow_step_ms(int energy) {
    if (energy < 0) energy = 0;
    if (energy > 8) energy = 8;
    return DC_FLOW_STEPS[energy];
}

/* Demo reserve model: typing replenishes, then idle slowly drains the tank. */
static uint8_t dc_water_level(const kso_state_t *s) {
    uint32_t total = dc_press_total(s);
    uint32_t level = 24u + (total % 40u) + (uint32_t)(s->wpm / 5u);
    uint32_t idle = dc_press_age(s);
    uint32_t decay;

    if (dc_recent_press(s)) level += 12u;
    if (level > 96u) level = 96u;
    if (idle > 120000u) idle = 120000u;
    decay = idle > 2000u ? (idle - 2000u) / 2000u : 0u;
    if (decay + 6u >= level) return 6u;
    return (uint8_t)(level - decay);
}

static uint32_t dc_path_length(const dc_point_t *path, uint32_t count) {
    uint32_t total = 0u;
    for (uint32_t i = 0u; i + 1u < count; i++) {
        int dx = (int)path[i + 1u].x - (int)path[i].x;
        int dy = (int)path[i + 1u].y - (int)path[i].y;
        total += (uint32_t)(dx < 0 ? -dx : dx);
        total += (uint32_t)(dy < 0 ? -dy : dy);
    }
    return total;
}

/* Locate a point on an axis-aligned polyline, walking at one pixel per unit. */
static void dc_path_point(const dc_point_t *path, uint32_t count, uint32_t pos,
                          int *x, int *y) {
    uint32_t total = dc_path_length(path, count);
    if (total == 0u || count < 2u) {
        *x = path[0].x;
        *y = path[0].y;
        return;
    }
    pos %= total;
    for (uint32_t i = 0u; i + 1u < count; i++) {
        int x0 = path[i].x;
        int y0 = path[i].y;
        int x1 = path[i + 1u].x;
        int y1 = path[i + 1u].y;
        int dx = x1 - x0;
        int dy = y1 - y0;
        uint32_t len = (uint32_t)(dx < 0 ? -dx : dx) +
                       (uint32_t)(dy < 0 ? -dy : dy);
        if (pos < len) {
            int d = (int)pos;
            *x = x0 + (dx > 0 ? d : dx < 0 ? -d : 0);
            *y = y0 + (dy > 0 ? d : dy < 0 ? -d : 0);
            return;
        }
        pos -= len;
    }
    *x = path[count - 1u].x;
    *y = path[count - 1u].y;
}

/* Double edges and broken ribs make each centerline read as a square tunnel. */
static void dc_tunnel_segment(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    if (y0 == y1) {
        int lo = x0 < x1 ? x0 : x1;
        int hi = x0 < x1 ? x1 : x0;
        int w = hi - lo + 1;
        kso_hline(c, lo, y0 - 3, w, true);
        kso_hline(c, lo, y0 + 3, w, true);
        for (int x = lo + 5; x < hi - 2; x += 8) {
            kso_px(c, x, y0 - 2, true);
            kso_px(c, x, y0 + 2, true);
        }
    } else {
        int lo = y0 < y1 ? y0 : y1;
        int hi = y0 < y1 ? y1 : y0;
        int h = hi - lo + 1;
        kso_vline(c, x0 - 3, lo, h, true);
        kso_vline(c, x0 + 3, lo, h, true);
        for (int y = lo + 5; y < hi - 2; y += 8) {
            kso_px(c, x0 - 2, y, true);
            kso_px(c, x0 + 2, y, true);
        }
    }
}

static void dc_tunnel_path(kso_canvas_t *c, const dc_point_t *path, uint32_t count) {
    for (uint32_t i = 0u; i + 1u < count; i++) {
        dc_tunnel_segment(c, path[i].x, path[i].y,
                          path[i + 1u].x, path[i + 1u].y);
    }
    for (uint32_t i = 0u; i < count; i++) {
        kso_rect(c, (int)path[i].x - 3, (int)path[i].y - 3, 7, 7, true);
    }
}

/* Narrow double-wall pipes use the same fixed-path droplet router. */
static void dc_pipe_segment(kso_canvas_t *c, int x0, int y0, int x1, int y1) {
    if (y0 == y1) {
        int lo = x0 < x1 ? x0 : x1;
        int hi = x0 < x1 ? x1 : x0;
        int w = hi - lo + 1;
        kso_hline(c, lo, y0 - 2, w, true);
        kso_hline(c, lo, y0 + 2, w, true);
    } else {
        int lo = y0 < y1 ? y0 : y1;
        int hi = y0 < y1 ? y1 : y0;
        int h = hi - lo + 1;
        kso_vline(c, x0 - 2, lo, h, true);
        kso_vline(c, x0 + 2, lo, h, true);
    }
}

static void dc_pipe_path(kso_canvas_t *c, const dc_point_t *path, uint32_t count) {
    for (uint32_t i = 0u; i + 1u < count; i++) {
        dc_pipe_segment(c, path[i].x, path[i].y,
                        path[i + 1u].x, path[i + 1u].y);
    }
    for (uint32_t i = 0u; i < count; i++) {
        kso_rect(c, (int)path[i].x - 2, (int)path[i].y - 2, 5, 5, true);
    }
}

/* Press count offsets every route, so a key event visibly advances the flow.
 * Droplets run at constant speed: this is a continuous ambient loop, where
 * the spec permits linear motion. */
static void dc_flow_on_path(kso_canvas_t *c, const kso_state_t *s,
                            const dc_point_t *path, uint32_t count, int drops,
                            uint32_t salt, const uint8_t *mask, int mask_h) {
    uint32_t length = dc_path_length(path, count);
    uint32_t spacing = length / (uint32_t)drops;
    uint32_t step = dc_flow_step_ms(dc_flow_intensity(s));
    uint32_t travel = s->now_ms / step + dc_press_total(s) * 5u + salt * 11u;

    for (int i = 0; i < drops; i++) {
        uint32_t h = dc_hash((uint32_t)i + salt, salt);
        uint32_t pos = travel + (uint32_t)i * spacing + (h & 7u);
        int x;
        int y;
        dc_path_point(path, count, pos, &x, &y);
        kso_blit_mask(c, x - 1, y - mask_h / 2, 3, mask_h, mask, true);
    }
}

/* A dark open gate passes droplets; a filled closed gate blocks them.
 * `amount` (0..256) is the eased iris position: the blocker shrinks from
 * both ends as the sluice opens. The active sparkle is a Bayer-dithered
 * pulse on a 100ms-quantized sine instead of a binary blink. */
static void dc_gate(kso_canvas_t *c, int x, int y, int amount, bool active,
                    uint32_t now_ms) {
    kso_fill_rect(c, x - 3, y - 3, 7, 7, false);
    kso_rect(c, x - 3, y - 3, 7, 7, true);
    if (amount >= 256) {
        kso_vline(c, x - 2, y - 2, 5, true);
        kso_vline(c, x + 2, y - 2, 5, true);
    } else if (amount <= 0) {
        kso_fill_rect(c, x - 2, y - 2, 5, 5, true);
    } else {
        int h = 5 - (5 * amount) / 256;
        kso_fill_rect(c, x - 2, y - 2, 5, h, true);
        kso_fill_rect(c, x - 2, y + 3 - h, 5, h, true);
    }
    if (active) {
        int level = 8 + (kso_sin32(now_ms / 200u) * 8) / 127;
        dither_px(c, x - 4, y - 4, level);
        dither_px(c, x + 4, y - 4, level);
        dither_px(c, x - 4, y + 4, level);
        dither_px(c, x + 4, y + 4, level);
    }
}

/* Unsigned decimal, right aligned to an exclusive edge, without stdio. */
static void dc_draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + (int)(value % 10u));
        value /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

static void dc_status_cell(kso_canvas_t *c, int x, int y, char label, bool active) {
    char text[2] = {label, '\0'};
    if (active) {
        kso_fill_rect(c, x, y, 7, 7, true);
        kso_draw_text_centered(c, x + 3, y, text, false);
    } else {
        kso_rect(c, x, y, 7, 7, true);
        kso_draw_text_centered(c, x + 3, y, text, true);
    }
}

static int dc_surface_y(int x) {
    return 33 + (kso_sin32((uint32_t)x / 5u) * 2) / 127 +
           (kso_sin32((uint32_t)x / 11u + 7u)) / 127;
}

static void dc_inhabitant(kso_canvas_t *c, int x, int y, bool step_b) {
    const uint8_t *mask = step_b ? DC_INHABITANT_B : DC_INHABITANT_A;
    kso_blit_mask(c, x, y, 5, 7, mask, true);
    kso_px(c, x + 2, y + 2, false); /* narrow dark face opening */
}

/* HERO hop envelope for the walker: 100ms anticipation dip (1px down),
 * then a 400ms parabolic arc (sine half-period, 3px up) landing at zero. */
static int dc_hop_offset(uint32_t age) {
    if (age >= 500u) return 0;
    if (age < 100u) return 1;  /* anticipation dip */
    int p = progress256(age - 100u, 400u);
    return -(kso_sin32((uint32_t)(p / 16)) * 3) / 127;
}

static void dc_surface(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = dc_press_total(s);
    uint32_t age = dc_press_age(s);
    int old_y = dc_surface_y(0);

    /* An angular sun and hashed, slowly drifting sky motes. Mote divisors
     * are quantized to 100ms multiples (100/200/300ms). */
    kso_line(c, 52, 11, 56, 15, true);
    kso_line(c, 56, 15, 52, 19, true);
    kso_line(c, 52, 19, 48, 15, true);
    kso_line(c, 48, 15, 52, 11, true);
    kso_hline(c, 50, 7, 5, true);
    kso_vline(c, 52, 9, 2, true);
    for (uint32_t i = 0u; i < 10u; i++) {
        uint32_t h = dc_hash(i + 11u, 23u);
        int x = (int)((h + s->now_ms / (100u + (i % 3u) * 100u)) % 64u);
        int y = 11 + (int)((h * 7u + i * 13u) % 17u);
        if (x > 45 && y < 22) continue;
        kso_px(c, x, y, true);
    }

    for (int x = 1; x < 64; x++) {
        int y = dc_surface_y(x);
        kso_line(c, x - 1, old_y, x, y, true);
        old_y = y;
    }
    for (uint32_t i = 0u; i < 7u; i++) {
        uint32_t h = dc_hash(i + 31u, 9u);
        int x = (int)((h + s->now_ms / (100u + (i & 1u) * 100u)) % 64u);
        int y = dc_surface_y(x) - 1 - (int)(i & 1u);
        kso_px(c, x, y, true);
    }

    /* One walker and one sentry are original geometric robed figures. The
     * walker is the HERO: it dips for 100ms (anticipation) then rides a
     * 400ms arc on each press; the sentry holds still as the anchor. */
    int walker_x = 2 + (int)((s->now_ms / 300u + total * 3u) % 36u);
    int walker_y = dc_surface_y(walker_x + 2) - 7;
    if (s->last_press_ms != 0u) walker_y += dc_hop_offset(age);
    int sentry_y = dc_surface_y(51) - 7;
    bool step_b = ((s->now_ms / 300u) & 1u) != 0u;
    dc_inhabitant(c, walker_x, walker_y, step_b);
    dc_inhabitant(c, 49, sentry_y, !step_b);
    kso_vline(c, 55, sentry_y + 1, 7, true); /* sentry staff */

    /* Cutaway frame below the surface. */
    kso_hline(c, 1, 39, 62, true);
    kso_vline(c, 1, 39, 71, true);
    kso_vline(c, 62, 39, 71, true);
    kso_hline(c, 1, 109, 62, true);
    for (int y = 45; y < 106; y += 11) {
        kso_hline(c, 3, y, 2 + (y & 2), true);
        kso_hline(c, 58, y + 4, 3, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = dc_flow_intensity(s);
    uint32_t total = dc_press_total(s);
    uint32_t salt = (total % 251u) + (uint32_t)s->layer * 17u;
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    int gate_a = dc_gate_amount(s, 0);
    int gate_b = dc_gate_amount(s, 1);

    kso_draw_text_centered(c, 32, 1, "SIETCH", true);
    dc_surface(c, s);

    dc_tunnel_path(c, DC_MAIN_PATH, DC_ARRAY_COUNT(DC_MAIN_PATH));
    dc_tunnel_path(c, DC_LOOP_PATH, DC_ARRAY_COUNT(DC_LOOP_PATH));
    dc_tunnel_segment(c, 39, 66, 39, 72);
    dc_tunnel_segment(c, 39, 81, 39, 87);

    dc_gate(c, 9, 47, gate_a, (s->layer & 1u) == 0u, s->now_ms);
    dc_gate(c, 53, 47, gate_b, (s->layer & 1u) != 0u, s->now_ms);

    dc_flow_on_path(c, s, DC_MAIN_PATH, DC_ARRAY_COUNT(DC_MAIN_PATH),
                    3 + energy / 2, salt, DC_DROP, 5);
    dc_flow_on_path(c, s, DC_LOOP_PATH, DC_ARRAY_COUNT(DC_LOOP_PATH),
                    1 + energy / 3, salt + 37u, DC_DROP, 5);

    kso_draw_text(c, 0, 112, "WPM", true);
    dc_draw_u32_right(c, 64, 112, s->wpm);
    kso_draw_marquee_centered(c, 0, 64, 121, lname, s->now_ms, true);
}

static void dc_reservoir(kso_canvas_t *c, const kso_state_t *s, int energy,
                         uint32_t salt) {
    uint8_t level = dc_water_level(s);
    uint32_t age = dc_press_age(s);
    int surface_target =
        DC_WATER_BOTTOM - (int)((uint32_t)DC_WATER_RANGE * level / 100u);
    uint32_t step = dc_flow_step_ms(energy);

    /* HERO: the surge. For 100ms after a press the waterline dips 1px
     * (anticipation), then rises to the new level on a 400ms ease_out. */
    int surface = surface_target;
    if (s->last_press_ms != 0u && age < 500u && level > 6u) {
        int old_level = (int)level - 12;  /* strip the recent-press bonus */
        if (old_level < 6) old_level = 6;
        int old_surface =
            DC_WATER_BOTTOM - (int)((uint32_t)DC_WATER_RANGE *
                                    (uint32_t)old_level / 100u);
        if (age < 100u) {
            surface = old_surface + 1;  /* anticipation dip */
        } else {
            int e = ease_out(progress256(age - 100u, 400u));
            surface = old_surface + (surface_target - old_surface) * e / 256;
        }
    }

    kso_rect(c, 7, 23, 50, 60, true);
    kso_fill_rect(c, 10, 26, 44, 54, false);

    /* Angular braces make the rectangular cutaway read as a built cistern. */
    kso_line(c, 10, 30, 15, 26, true);
    kso_line(c, 53, 30, 48, 26, true);
    kso_line(c, 10, 75, 15, 79, true);
    kso_line(c, 53, 75, 48, 79, true);

    /* Sparse horizontal water hatching leaves the monochrome scene readable.
     * SUPPORT: the five rows under the waterline wet in a 100ms-staggered
     * Bayer ripple (500ms cap) as the surge lands. */
    int row_idx = 0;
    for (int y = surface + 4; y <= DC_WATER_BOTTOM; y += 3, row_idx++) {
        int hatch = 16;
        if (s->last_press_ms != 0u && age < 600u && row_idx < 5) {
            uint32_t done = (uint32_t)(row_idx + 1) * 100u;
            if (age < done) {
                hatch = (ease_out(progress256(age, done)) * 16) / 256;
            }
        }
        int start = 11 + ((y / 3) & 1) * 2;
        for (int x = start; x < 53; x += 5) {
            if (hatch >= 16) {
                kso_hline(c, x, y, 2, true);
            } else {
                dither_px(c, x, y, hatch);
                dither_px(c, x + 1, y, hatch);
            }
        }
    }

    /* A continuous integer-sine waterline, with a dotted second crest. */
    int old_x = 10;
    int old_y = surface + (kso_sin32(s->now_ms / 200u + 3u) * 2) / 127;
    for (int x = 11; x <= 53; x++) {
        int y = surface +
                (kso_sin32(s->now_ms / 200u + (uint32_t)x / 3u) * 2) / 127;
        kso_line(c, old_x, old_y, x, y, true);
        if ((x & 3) == 0) kso_px(c, x, y + 2, true);
        old_x = x;
        old_y = y;
    }

    /* WPM-driven bubbles rise only when enough water covers them.
     * Follow-through: for 200ms after the surge lands, each bubble keeps a
     * dithered rise-trail that fades on ease_in (trailing elements settle
     * one frame after the hero stops). */
    int span = DC_WATER_BOTTOM - surface - 4;
    if (span > 4) {
        for (int i = 0; i < 1 + energy / 2; i++) {
            uint32_t h = dc_hash((uint32_t)i + 71u, salt);
            int y = DC_WATER_BOTTOM -
                    (int)((s->now_ms / step + (uint32_t)i * 7u + h) %
                          (uint32_t)span);
            int x = 14 + (int)(h % 36u) +
                    (kso_sin32(s->now_ms / 200u + (uint32_t)i * 7u) * 2) / 127;
            if (y > surface + 2) {
                kso_fill_circle(c, x, y, 1, true);
                if (s->last_press_ms != 0u && age >= 500u && age < 700u) {
                    int trail =
                        16 - (ease_in(progress256(age - 500u, 200u)) * 16) / 256;
                    dither_px(c, x, y + 2, trail);
                }
            }
        }
    }

    /* External graduations remain visible on either side of the outlet pipe. */
    for (int i = 0; i < 5; i++) {
        int y = 32 + i * 11;
        kso_hline(c, 58, y, 2 + (i & 1), true);
    }
}

/* Bayer-dithered alarm diamond: `level` 0..16 simulates the pulse. */
static void dc_alarm_diamond(kso_canvas_t *c, int cx, int cy, int level) {
    dither_px(c, cx, cy - 2, level);
    dither_px(c, cx - 1, cy - 1, level);
    dither_px(c, cx, cy - 1, level);
    dither_px(c, cx + 1, cy - 1, level);
    dither_px(c, cx - 2, cy, level);
    dither_px(c, cx - 1, cy, level);
    dither_px(c, cx, cy, level);
    dither_px(c, cx + 1, cy, level);
    dither_px(c, cx + 2, cy, level);
    dither_px(c, cx - 1, cy + 1, level);
    dither_px(c, cx, cy + 1, level);
    dither_px(c, cx + 1, cy + 1, level);
    dither_px(c, cx, cy + 2, level);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = dc_flow_intensity(s);
    uint32_t total = dc_press_total(s);
    uint32_t salt = (total % 251u) + (uint32_t)s->layer * 17u;
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    int inlet_amount = dc_gate_amount(s, 0);
    int outlet_amount = dc_gate_amount(s, 1);
    bool inlet_open = inlet_amount > 128;
    bool outlet_open = outlet_amount > 128;

    kso_draw_text_centered(c, 32, 1, "CISTERN", true);
    kso_draw_marquee_centered(c, 1, 62, 10, lname, s->now_ms, true);

    dc_pipe_path(c, DC_INLET_PATH, DC_ARRAY_COUNT(DC_INLET_PATH));
    dc_pipe_path(c, DC_OUTLET_PATH, DC_ARRAY_COUNT(DC_OUTLET_PATH));
    dc_reservoir(c, s, energy, salt);
    dc_gate(c, 7, 52, inlet_amount, (s->layer & 1u) == 0u, s->now_ms);
    dc_gate(c, 56, 60, outlet_amount, (s->layer & 1u) != 0u, s->now_ms);

    dc_flow_on_path(c, s, DC_INLET_PATH, DC_ARRAY_COUNT(DC_INLET_PATH),
                    1 + energy / 3, salt + 53u, DC_PIPE_DROP, 3);
    dc_flow_on_path(c, s, DC_OUTLET_PATH, DC_ARRAY_COUNT(DC_OUTLET_PATH),
                    1 + energy / 3, salt + 79u, DC_PIPE_DROP, 3);

    /* Outlet arrow, kept above the readout rows. */
    kso_px(c, 61, 82, true);
    kso_hline(c, 60, 81, 3, true);

    /* WPM and eight flow-intensity bars. */
    kso_draw_text(c, 0, 85, "WPM", true);
    dc_draw_u32_right(c, 64, 85, s->wpm);
    for (int i = 0; i < 8; i++) {
        int x = 22 + i * 3;
        if (i < energy) kso_fill_rect(c, x, 87, 2, 4, true);
        else kso_px(c, x, 90, true);
    }

    /* Layer number plus modifier-held sluice cells. */
    kso_draw_text(c, 0, 94, "L", true);
    dc_draw_u32_right(c, 25, 94, s->layer);
    dc_status_cell(c, 28, 94, 'C', (s->mods & KSO_MOD_CTRL) != 0);
    dc_status_cell(c, 37, 94, 'S', (s->mods & KSO_MOD_SHIFT) != 0);
    dc_status_cell(c, 46, 94, 'A', (s->mods & KSO_MOD_ALT) != 0);
    dc_status_cell(c, 55, 94, 'G', (s->mods & KSO_MOD_GUI) != 0);
    if (inlet_open || outlet_open) kso_hline(c, 7, 101, 18, true);

    /* Lock cells and a Bayer-pulsed geometric alarm when any lock is active. */
    kso_draw_text(c, 0, 103, "ALM", true);
    if (s->locks != 0u) {
        int level = 8 + (kso_sin32(s->now_ms / 200u) * 8) / 127;
        dc_alarm_diamond(c, 21, 106, level);
    }
    dc_status_cell(c, 27, 103, 'N', (s->locks & KSO_LOCK_NUM) != 0);
    dc_status_cell(c, 36, 103, 'C', (s->locks & KSO_LOCK_CAPS) != 0);
    dc_status_cell(c, 45, 103, 'S', (s->locks & KSO_LOCK_SCROLL) != 0);
    dc_status_cell(c, 54, 103, 'W', (s->locks & KSO_LOCK_CAPS_WORD) != 0);

    /* Full uint32 totals fit because the numeric field uses the whole row. */
    kso_draw_text(c, 0, 112, "L", true);
    dc_draw_u32_right(c, 64, 112, s->left_presses);
    kso_draw_text(c, 0, 121, "R", true);
    dc_draw_u32_right(c, 64, 121, s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
