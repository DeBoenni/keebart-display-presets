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
 */
#include "oled_canvas.h"

#define DC_ARRAY_COUNT(a) ((uint32_t)(sizeof(a) / sizeof((a)[0])))
#define DC_WATER_BOTTOM 79
#define DC_WATER_RANGE 50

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
    return s->last_press_ms != 0u && dc_press_age(s) < 1400u;
}

/* A recent press opens both gates; modifiers can hold either one open. */
static bool dc_gate_open(const kso_state_t *s, int gate) {
    if (dc_recent_press(s)) return true;
    if (gate == 0) {
        return (s->mods & (KSO_MOD_CTRL | KSO_MOD_ALT)) != 0;
    }
    return (s->mods & (KSO_MOD_SHIFT | KSO_MOD_GUI)) != 0;
}

/* Bounded 0..8 intensity keeps all flow divisors and geometry small. */
static int dc_flow_intensity(const kso_state_t *s) {
    int energy = (int)(s->wpm / 16u);
    if (dc_recent_press(s)) energy += 2;
    if (energy > 8) energy = 8;
    return energy;
}

static uint32_t dc_flow_step_ms(int energy) {
    return 240u - (uint32_t)energy * 22u;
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
    decay = idle > 2000u ? (idle - 2000u) / 1500u : 0u;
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

/* Press count offsets every route, so a key event visibly advances the flow. */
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

/* A dark open gate passes droplets; a filled closed gate blocks them. */
static void dc_gate(kso_canvas_t *c, int x, int y, bool open, bool active,
                    uint32_t now_ms) {
    kso_fill_rect(c, x - 3, y - 3, 7, 7, false);
    kso_rect(c, x - 3, y - 3, 7, 7, true);
    if (open) {
        kso_vline(c, x - 2, y - 2, 5, true);
        kso_vline(c, x + 2, y - 2, 5, true);
    } else {
        kso_fill_rect(c, x - 2, y - 2, 5, 5, true);
    }
    if (active && kso_sin32(now_ms / 120u) > 60) {
        kso_px(c, x - 4, y - 4, true);
        kso_px(c, x + 4, y - 4, true);
        kso_px(c, x - 4, y + 4, true);
        kso_px(c, x + 4, y + 4, true);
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

static void dc_surface(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = dc_press_total(s);
    int old_y = dc_surface_y(0);

    /* An angular sun and hashed, slowly drifting sky motes. */
    kso_line(c, 52, 11, 56, 15, true);
    kso_line(c, 56, 15, 52, 19, true);
    kso_line(c, 52, 19, 48, 15, true);
    kso_line(c, 48, 15, 52, 11, true);
    kso_hline(c, 50, 7, 5, true);
    kso_vline(c, 52, 9, 2, true);
    for (uint32_t i = 0u; i < 10u; i++) {
        uint32_t h = dc_hash(i + 11u, 23u);
        int x = (int)((h + s->now_ms / (90u + i * 7u)) % 64u);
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
        int x = (int)((h + s->now_ms / (65u + i * 5u)) % 64u);
        int y = dc_surface_y(x) - 1 - (int)(i & 1u);
        kso_px(c, x, y, true);
    }

    /* One walker and one sentry are original geometric robed figures. */
    int walker_x = 2 + (int)((s->now_ms / 300u + total * 3u) % 36u);
    int walker_y = dc_surface_y(walker_x + 2) - 7;
    int sentry_y = dc_surface_y(51) - 7;
    bool step_b = ((s->now_ms / 280u) & 1u) != 0u;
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
    bool gate_a = dc_gate_open(s, 0);
    bool gate_b = dc_gate_open(s, 1);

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
    int surface = DC_WATER_BOTTOM - (int)((uint32_t)DC_WATER_RANGE * level / 100u);
    uint32_t step = dc_flow_step_ms(energy);

    kso_rect(c, 7, 23, 50, 60, true);
    kso_fill_rect(c, 10, 26, 44, 54, false);

    /* Angular braces make the rectangular cutaway read as a built cistern. */
    kso_line(c, 10, 30, 15, 26, true);
    kso_line(c, 53, 30, 48, 26, true);
    kso_line(c, 10, 75, 15, 79, true);
    kso_line(c, 53, 75, 48, 79, true);

    /* Sparse horizontal water hatching leaves the monochrome scene readable. */
    for (int y = surface + 4; y <= DC_WATER_BOTTOM; y += 3) {
        int start = 11 + ((y / 3) & 1) * 2;
        for (int x = start; x < 53; x += 5) {
            kso_hline(c, x, y, 2, true);
        }
    }

    /* A continuous integer-sine waterline, with a dotted second crest. */
    int old_x = 10;
    int old_y = surface + (kso_sin32(s->now_ms / 160u + 3u) * 2) / 127;
    for (int x = 11; x <= 53; x++) {
        int y = surface +
                (kso_sin32(s->now_ms / 160u + (uint32_t)x / 3u) * 2) / 127;
        kso_line(c, old_x, old_y, x, y, true);
        if ((x & 3) == 0) kso_px(c, x, y + 2, true);
        old_x = x;
        old_y = y;
    }

    /* WPM-driven bubbles rise only when enough water covers them. */
    int span = DC_WATER_BOTTOM - surface - 4;
    if (span > 4) {
        for (int i = 0; i < 1 + energy / 2; i++) {
            uint32_t h = dc_hash((uint32_t)i + 71u, salt);
            int y = DC_WATER_BOTTOM -
                    (int)((s->now_ms / (step + 30u) + (uint32_t)i * 7u + h) %
                          (uint32_t)span);
            int x = 14 + (int)(h % 36u) +
                    (kso_sin32(s->now_ms / 150u + (uint32_t)i * 7u) * 2) / 127;
            if (y > surface + 2) kso_fill_circle(c, x, y, 1, true);
        }
    }

    /* External graduations remain visible on either side of the outlet pipe. */
    for (int i = 0; i < 5; i++) {
        int y = 32 + i * 11;
        kso_hline(c, 58, y, 2 + (i & 1), true);
    }
}

static void dc_alarm_diamond(kso_canvas_t *c, int cx, int cy) {
    kso_px(c, cx, cy - 2, true);
    kso_hline(c, cx - 1, cy - 1, 3, true);
    kso_hline(c, cx - 2, cy, 5, true);
    kso_hline(c, cx - 1, cy + 1, 3, true);
    kso_px(c, cx, cy + 2, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = dc_flow_intensity(s);
    uint32_t total = dc_press_total(s);
    uint32_t salt = (total % 251u) + (uint32_t)s->layer * 17u;
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    bool inlet_open = dc_gate_open(s, 0);
    bool outlet_open = dc_gate_open(s, 1);

    kso_draw_text_centered(c, 32, 1, "CISTERN", true);
    kso_draw_marquee_centered(c, 1, 62, 10, lname, s->now_ms, true);

    dc_pipe_path(c, DC_INLET_PATH, DC_ARRAY_COUNT(DC_INLET_PATH));
    dc_pipe_path(c, DC_OUTLET_PATH, DC_ARRAY_COUNT(DC_OUTLET_PATH));
    dc_reservoir(c, s, energy, salt);
    dc_gate(c, 7, 52, inlet_open, (s->layer & 1u) == 0u, s->now_ms);
    dc_gate(c, 56, 60, outlet_open, (s->layer & 1u) != 0u, s->now_ms);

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

    /* Lock cells and a blinking geometric alarm when any lock is active. */
    kso_draw_text(c, 0, 103, "ALM", true);
    if (s->locks != 0u && kso_sin32(s->now_ms / 130u) > -30) {
        dc_alarm_diamond(c, 21, 106);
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
