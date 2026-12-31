// Animation: always
/*
 * PoC 53 — "Orbital Bombardment" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: about 10 fps while awake. Three deterministic kinetic-strike
 * cycles share one clock; typing shortens their period without moving the
 * layout. All artwork is original geometric pixel art, with no stored state.
 *
 * Left:  falling strike streaks hit an original gothic skyline of pointed
 *        spires and blocky hab-stacks. Impacts flash, cast expanding rings,
 *        throw debris, and leave a rising dithered smoke column.
 * Right: a targeting grid with a sweeping crosshair, incoming target boxes,
 *        X impact markers, coordinates, a strike counter, and WPM readout.
 */
#include "oled_canvas.h"

#define ORB_LANES 3
#define ORB_SITE_COUNT 5
#define ORB_BASE_PERIOD_MS 3600u
#define ORB_FALL_MS 620u
#define ORB_FX_MS 1600u
#define ORB_RING_MS 700u
#define ORB_DEBRIS_MS 950u
#define ORB_SMOKE_LIFE_MS 1000u

typedef struct {
    uint32_t phase;
    uint32_t cycle;
    uint32_t hash;
    uint8_t site;
} orb_strike_t;

/* Impact sites coincide with the original skyline's roof and spire tips. */
static const int8_t ORB_SITE_X[ORB_SITE_COUNT] = {10, 23, 34, 50, 58};
static const int8_t ORB_SITE_Y[ORB_SITE_COUNT] = {68, 86, 58, 94, 70};
static const int8_t ORB_MARK_X[ORB_SITE_COUNT] = {11, 24, 35, 47, 55};
static const int8_t ORB_MARK_Y[ORB_SITE_COUNT] = {75, 45, 61, 79, 36};

/* Original 5x5 impact mark, row-major and MSB-first. */
static const uint8_t ORB_X_MASK[5] = {0x88, 0x50, 0x20, 0x50, 0x88};

static uint32_t orb_period(uint8_t wpm) {
    uint32_t reduction = (uint32_t)wpm * 6u;
    if (reduction > 1200u) reduction = 1200u;
    return ORB_BASE_PERIOD_MS - reduction;
}

static void orb_get_strike(const kso_state_t *s, uint32_t period, int lane,
                           orb_strike_t *st) {
    uint32_t offset = (uint32_t)lane * (period / 3u);
    uint32_t shifted = s->now_ms + offset;
    st->phase = shifted % period;
    st->cycle = shifted / period;
    st->hash = st->cycle * 2654435761u + (uint32_t)lane * 97u + 31u;
    st->site = (uint8_t)((st->hash >> 24) % ORB_SITE_COUNT);
}

/* Integer midpoint circle, used for blast rings and the targeting reticle. */
static void orb_ring(kso_canvas_t *c, int cx, int cy, int r) {
    if (r <= 0) {
        kso_px(c, cx, cy, true);
        return;
    }
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        kso_px(c, cx + x, cy + y, true);
        kso_px(c, cx + y, cy + x, true);
        kso_px(c, cx - y, cy + x, true);
        kso_px(c, cx - x, cy + y, true);
        kso_px(c, cx - x, cy - y, true);
        kso_px(c, cx - y, cy - x, true);
        kso_px(c, cx + y, cy - x, true);
        kso_px(c, cx + x, cy - y, true);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

static void orb_spire(kso_canvas_t *c, int cx, int tip_y, int base_y,
                      int half_width) {
    int height = base_y - tip_y;
    if (height <= 0 || half_width <= 0) return;
    for (int row = 0; row <= height; row++) {
        int half = row * half_width / height;
        kso_hline(c, cx - half, tip_y + row, half * 2 + 1, true);
    }
}

/* Filled silhouette with cleared window slits and stepped hab-block roofs. */
static void orb_skyline(kso_canvas_t *c) {
    kso_fill_rect(c, 0, 104, 16, 24, true);
    kso_fill_rect(c, 3, 98, 10, 6, true);
    orb_spire(c, 10, 68, 106, 5);
    kso_fill_rect(c, 7, 96, 7, 32, true);

    kso_fill_rect(c, 16, 102, 15, 26, true);
    kso_fill_rect(c, 19, 94, 9, 8, true);
    kso_fill_rect(c, 21, 86, 5, 8, true);

    kso_fill_rect(c, 26, 100, 18, 28, true);
    kso_fill_rect(c, 29, 90, 11, 10, true);
    orb_spire(c, 34, 58, 96, 8);
    kso_fill_rect(c, 31, 88, 7, 40, true);
    orb_spire(c, 27, 78, 104, 3);
    orb_spire(c, 42, 76, 104, 3);

    kso_fill_rect(c, 43, 104, 14, 24, true);
    kso_fill_rect(c, 46, 94, 9, 10, true);
    orb_spire(c, 58, 70, 110, 5);
    kso_fill_rect(c, 55, 100, 6, 28, true);
    kso_fill_rect(c, 0, 120, 64, 8, true);
    kso_hline(c, 0, 119, 64, true);

    for (int y = 108; y < 120; y += 5) {
        kso_fill_rect(c, 3, y, 2, 2, false);
        kso_fill_rect(c, 11, y, 2, 2, false);
        kso_fill_rect(c, 47, y, 2, 2, false);
        kso_fill_rect(c, 52, y, 2, 2, false);
    }
    for (int y = 105; y < 119; y += 7) {
        kso_fill_rect(c, 19, y, 2, 3, false);
        kso_fill_rect(c, 26, y, 2, 3, false);
    }
    for (int y = 94; y < 118; y += 8) {
        kso_fill_rect(c, 32, y, 1, 3, false);
        kso_fill_rect(c, 36, y, 1, 3, false);
    }
}

static void orb_starfield(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = i * 2654435761u + 73u;
        int x = (int)((h >> 24) % 64u);
        int y = 23 + (int)((h >> 16) % 34u);
        int twinkle = kso_sin32(now_ms / 220u + i * 5u);
        if (twinkle > -90) {
            kso_px(c, x, y, true);
            if (twinkle > 110) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* Each puff has its own birth time, rise, sine sway, and dithered fade. */
static void orb_smoke(kso_canvas_t *c, int cx, int cy, uint32_t age,
                      uint32_t seed) {
    for (uint32_t j = 0; j < 10u; j++) {
        uint32_t birth = j * 65u;
        if (age < birth) continue;
        uint32_t local = age - birth;
        if (local >= ORB_SMOKE_LIFE_MS) continue;
        int rise = (int)(local * 38u / ORB_SMOKE_LIFE_MS);
        int spread = 2 + (int)(local / 300u);
        int sway = kso_sin32(local / 100u + j * 3u + seed) * spread / 127;
        int x = cx + sway;
        int y = cy - 2 - rise - (int)(j % 3u);
        bool on = local < 600u ||
                  (((unsigned)x + (unsigned)y + local / 80u + j) & 1u) == 0u;
        if (on) {
            kso_px(c, x, y, true);
            if (local < 350u && (j & 1u) == 0u) kso_px(c, x + 1, y, true);
        }
    }
}

static void orb_debris(kso_canvas_t *c, int cx, int cy, uint32_t age,
                       uint32_t seed) {
    if (age >= ORB_DEBRIS_MS) return;
    for (uint32_t i = 0; i < 12u; i++) {
        uint32_t direction = i * 2u + (seed & 7u);
        int dx = kso_sin32(direction);
        int dy = kso_sin32(direction + 8u);
        uint32_t speed = 24u + ((seed >> (i & 7u)) & 3u) * 6u;
        int dist = (int)(age * speed / ORB_DEBRIS_MS);
        int x = cx + dx * dist / 127;
        int y = cy + dy * dist / 127 + (int)(age * age / 24000u);
        bool on = age < 650u || ((age / 70u + i + seed) & 1u) == 0u;
        if (on) {
            kso_px(c, x, y, true);
            if (age < 250u) kso_px(c, x + 1, y, true);
        }
    }
}

static void orb_impact(kso_canvas_t *c, int cx, int cy, uint32_t age,
                       uint32_t seed) {
    if (age >= ORB_FX_MS) return;

    if (age < 140u) {
        kso_fill_circle(c, cx, cy, 1 + (int)(age / 35u), true);
        for (uint32_t i = 0; i < 8u; i++) {
            int dx = kso_sin32(i * 4u);
            int dy = kso_sin32(i * 4u + 8u);
            int inner = 4 + (int)(age / 35u);
            int outer = inner + 4;
            kso_line(c, cx + dx * inner / 127, cy + dy * inner / 127,
                     cx + dx * outer / 127, cy + dy * outer / 127, true);
        }
    }

    if (age < ORB_RING_MS &&
        (age < 550u || ((age / 70u) & 1u) == 0u)) {
        int radius = 2 + (int)(age * 20u / ORB_RING_MS);
        orb_ring(c, cx, cy, radius);
    }

    orb_debris(c, cx, cy, age, seed);
    orb_smoke(c, cx, cy, age, seed);
}

/* Returns bit 0 for an inbound streak and bit 1 for a fresh impact. */
static uint8_t orb_draw_strike(kso_canvas_t *c, const kso_state_t *s,
                               uint32_t period, int lane) {
    orb_strike_t st;
    orb_get_strike(s, period, lane, &st);
    int cx = ORB_SITE_X[st.site];
    int cy = ORB_SITE_Y[st.site];

    if (st.phase < ORB_FALL_MS) {
        int drift = (int)((st.hash >> 16) & 7u) - 3;
        int remaining = (int)(ORB_FALL_MS - st.phase);
        int head_y = -6 + (int)((uint32_t)(cy + 6) * st.phase / ORB_FALL_MS);
        int head_x = cx + remaining * drift / (int)ORB_FALL_MS;
        uint32_t tail_phase = st.phase > 140u ? st.phase - 140u : 0u;
        int tail_remaining = (int)(ORB_FALL_MS - tail_phase);
        int tail_y = -6 + (int)((uint32_t)(cy + 6) * tail_phase / ORB_FALL_MS);
        int tail_x = cx + tail_remaining * drift / (int)ORB_FALL_MS;
        kso_line(c, tail_x, tail_y, head_x, head_y, true);
        kso_px(c, head_x + 1, head_y, true);
        kso_px(c, head_x, head_y + 1, true);
        return 1u;
    }

    uint32_t age = st.phase - ORB_FALL_MS;
    orb_impact(c, cx, cy, age, st.hash);
    return age < 350u ? 2u : 0u;
}

static void orb_grid(kso_canvas_t *c) {
    kso_round_rect(c, 2, 23, 60, 71, 2, true);
    for (int x = 10; x < 62; x += 13) {
        for (int y = 27; y < 92; y += 4) kso_px(c, x, y, true);
    }
    for (int y = 33; y < 92; y += 12) {
        for (int x = 6; x < 62; x += 4) kso_px(c, x, y, true);
    }
}

static void orb_reticle(kso_canvas_t *c, uint32_t now_ms) {
    const int cx = 32;
    const int cy = 58;
    orb_ring(c, cx, cy, 13);
    kso_hline(c, cx - 21, cy, 7, true);
    kso_hline(c, cx + 15, cy, 7, true);
    kso_vline(c, cx, cy - 21, 7, true);
    kso_vline(c, cx, cy + 15, 7, true);
    kso_fill_circle(c, cx, cy, 1, true);

    uint32_t angle = now_ms / 45u;
    int dx = kso_sin32(angle);
    int dy = kso_sin32(angle + 8u);
    int ex = cx + dx * 22 / 127;
    int ey = cy + dy * 22 / 127;
    kso_line(c, cx, cy, ex, ey, true);
    kso_px(c, ex, ey, true);
}

static void orb_coordinate_text(char text[8], int x, int y) {
    text[0] = 'X';
    text[1] = (char)('0' + (x / 10) % 10);
    text[2] = (char)('0' + x % 10);
    text[3] = ' ';
    text[4] = 'Y';
    text[5] = (char)('0' + (y / 10) % 10);
    text[6] = (char)('0' + y % 10);
    text[7] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = orb_period(s->wpm);
    uint8_t status = 0u;
    orb_starfield(c, s->now_ms);
    for (int lane = 0; lane < ORB_LANES; lane++) {
        status |= orb_draw_strike(c, s, period, lane);
    }
    orb_skyline(c);

    kso_draw_text_centered(c, 32, 2, "ORBITAL", true);
    kso_hline(c, 8, 11, 48, true);
    if ((status & 1u) != 0u) {
        kso_draw_text_centered(c, 32, 13, "INBOUND", true);
    } else if ((status & 2u) != 0u) {
        kso_draw_text_centered(c, 32, 13, "IMPACT", true);
    } else {
        kso_draw_text_centered(c, 32, 13, "TRACKING", true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = orb_period(s->wpm);
    uint32_t strikes = 0u;
    uint32_t latest_age = 0xffffffffu;
    int latest_site = -1;

    kso_draw_text_centered(c, 32, 2, "BOMBARDMENT", true);
    kso_draw_text_centered(c, 32, 12, "TARGETING", true);
    kso_hline(c, 4, 20, 56, true);
    orb_grid(c);

    for (int lane = 0; lane < ORB_LANES; lane++) {
        orb_strike_t st;
        orb_get_strike(s, period, lane, &st);
        strikes += st.cycle;
        int mx = ORB_MARK_X[st.site];
        int my = ORB_MARK_Y[st.site];
        if (st.phase < ORB_FALL_MS) {
            kso_rect(c, mx - 2, my - 2, 5, 5, true);
            continue;
        }

        uint32_t age = st.phase - ORB_FALL_MS;
        kso_blit_mask(c, mx - 2, my - 2, 5, 5, ORB_X_MASK, true);
        if (age < 250u) orb_ring(c, mx, my, 4);
        if (age < latest_age) {
            latest_age = age;
            latest_site = (int)st.site;
        }
    }
    orb_reticle(c, s->now_ms);

    if (latest_site >= 0) {
        char coordinate[8];
        orb_coordinate_text(coordinate, ORB_SITE_X[latest_site],
                            ORB_SITE_Y[latest_site]);
        kso_draw_text_centered(c, 32, 98, coordinate, true);
    } else {
        kso_draw_text_centered(c, 32, 98, "ACQUIRING", true);
    }

    char number[4];
    uint32_t shown = strikes % 1000u;
    number[0] = (char)('0' + (shown / 100u) % 10u);
    number[1] = (char)('0' + (shown / 10u) % 10u);
    number[2] = (char)('0' + shown % 10u);
    number[3] = '\0';
    kso_draw_text(c, 2, 110, "STRIKES", true);
    kso_draw_text(c, 45, 110, number, true);

    shown = s->wpm;
    number[0] = (char)('0' + (shown / 100u) % 10u);
    number[1] = (char)('0' + (shown / 10u) % 10u);
    number[2] = (char)('0' + shown % 10u);
    kso_draw_text(c, 2, 121, "WPM", true);
    kso_draw_text(c, 26, 121, number, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
