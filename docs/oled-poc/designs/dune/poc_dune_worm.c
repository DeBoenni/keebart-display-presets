// Animation: always
/*
 * PoC 54 — "Sandworm Emergence" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: intended for 10 fps while awake. Every pixel derives from
 * now_ms and the current state snapshot. Recent typing and WPM raise the
 * arch and shorten the cycle. All geometry uses original integer-only art.
 *
 * Left:  a filled sun and layered dunes surround a cleared, segmented arch
 *        with a lit contour and concentric mouth rings. A tiny rider gives
 *        scale while hashed grains fall around the right-hand dive.
 * Right: a subsurface cutaway with a dotted tunnel, depth ticks, a traveling
 *        segmented body and a pressure ring. Layer and WPM readouts sit in
 *        cleared panels at the top and bottom.
 *
 * Motion: ease-in-out family. HERO: the emergence cycle — the arch dips 2 px
 * for 100 ms at the cycle seam (anticipation), then the head traverses on an
 * ease_in_out curve (accelerates out, decelerates back) while the arch
 * breathes on a slow sine. SUPPORT: the subsurface head descends on the same
 * eased curve and the pressure ring lags it by one frame (follow-through).
 * STAGGER: the eight subsurface body segments ride the eased descent in
 * pairs 100 ms apart (400 ms total, under the 500 ms cap) — an inchworm
 * undulation instead of a rigid train. TEXTURE: falling grains run on
 * 100 ms-quantized periods and a Bayer-dithered haze thickens around the
 * dive; the dune layers hold as the anchor. All durations are multiples of
 * 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define DW_BASE_Y 103
#define DW_BODY_R 6
#define DW_SEGMENTS 8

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

/* Derived motion is shared by both views; no state persists between frames. */
typedef struct {
    uint32_t cycle_ms;
    uint32_t phase;
    uint32_t head_phase;
    int energy;
    int arc_height;
    int head_x;
} dw_motion_t;

/* Cheap deterministic hash, returning eight bits for placement and timing. */
static uint32_t dw_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static dw_motion_t dw_motion_of(const kso_state_t *s) {
    dw_motion_t m;
    int energy = (int)(s->wpm / 16u);
    if (energy > 5) energy = 5;
    if (s->last_press_ms != 0u && s->now_ms - s->last_press_ms < 1800u) {
        energy += 3;
    }
    if (energy > 7) energy = 7;

    m.energy = energy;
    m.cycle_ms = 16000u - (uint32_t)energy * 1000u;
    m.phase = (s->now_ms % m.cycle_ms + m.cycle_ms / 4u) % m.cycle_ms;
    m.head_phase = (m.phase + m.cycle_ms / 4u) % m.cycle_ms;

    int wave = kso_sin32(m.phase * 32u / m.cycle_ms);
    int t;
    m.arc_height = 5 + (wave + 127) * (42 + energy * 2) / 254;
    /* Anticipation: a 100 ms ground-dip at the cycle seam before the arch
     * swells again. */
    if (m.phase < 100u) m.arc_height -= 2;
    /* Eased traverse: the head accelerates out and decelerates back
     * (ease_in_out) instead of crossing at constant speed. */
    t = ease_in_out(progress256(m.head_phase, m.cycle_ms));
    m.head_x = -8 + t * 80 / 256;
    return m;
}

/* Half-sine arch spanning x=-8..72, with both ends buried at the base row. */
static int dw_worm_y(int x, int height) {
    if (x <= -8 || x >= 72) return DW_BASE_Y;
    int t = (x + 8) * 16 / 80;
    return DW_BASE_Y - kso_sin32((uint32_t)t) * height / 127;
}

static int dw_dune_y(int x, int base, int amp, uint32_t phase) {
    return base + kso_sin32(phase + (uint32_t)x / 2u) * amp / 127;
}

/* Original 5x7 geometric rider, row-major and MSB-first. */
static const uint8_t DW_RIDER_5X7[7] = {
    0x20, /* ..#.. */
    0x70, /* .###. */
    0x20, /* ..#.. */
    0xF8, /* ##### */
    0x70, /* .###. */
    0x20, /* ..#.. */
    0x50  /* .#.#. */
};

static void dw_back_dune(kso_canvas_t *c) {
    for (int x = 0; x < 64; x++) {
        int y = dw_dune_y(x, 88, 4, 2u);
        kso_px(c, x, y, true);
        if ((x & 3) == 0) {
            kso_px(c, x, y + 4 + (int)(dw_hash((uint32_t)x) & 3u), true);
        }
    }
}

/* Clear the body first, then add lit edges, ribs, mouth rings and rider. */
static void dw_surface_worm(kso_canvas_t *c, const dw_motion_t *m) {
    for (int x = -8; x <= 72; x += 2) {
        kso_fill_circle(c, x, dw_worm_y(x, m->arc_height), DW_BODY_R, false);
    }

    int prev_x = -8;
    int prev_y = dw_worm_y(prev_x, m->arc_height);
    for (int x = -6; x <= 72; x += 2) {
        int y = dw_worm_y(x, m->arc_height);
        kso_line(c, prev_x, prev_y - DW_BODY_R, x, y - DW_BODY_R, true);
        kso_line(c, prev_x, prev_y + DW_BODY_R, x, y + DW_BODY_R, true);
        prev_x = x;
        prev_y = y;
    }

    for (int x = -4; x <= 68; x += 8) {
        int y = dw_worm_y(x, m->arc_height);
        kso_line(c, x - 1, y - 4, x + 1, y + 4, true);
    }

    int hx = m->head_x;
    int hy = dw_worm_y(hx, m->arc_height);
    kso_fill_circle(c, hx, hy, 7, true);
    kso_fill_circle(c, hx, hy, 5, false);
    kso_fill_circle(c, hx, hy, 3, true);
    kso_fill_circle(c, hx, hy, 1, false);
    kso_px(c, hx - 8, hy, true);
    kso_px(c, hx + 8, hy, true);
    kso_px(c, hx, hy - 8, true);
    kso_px(c, hx, hy + 8, true);

    /* Choose ink against the local background so the rider reads on sun or sky. */
    bool rider_on = !kso_get_px(c, hx, hy - 10);
    kso_blit_mask(c, hx - 2, hy - 13, 5, 7, DW_RIDER_5X7, rider_on);
}

/* Alternate filled and cleared ridges to bury the arch in three dune layers. */
static void dw_foreground_dunes(kso_canvas_t *c) {
    for (int x = 0; x < 64; x++) {
        int y = dw_dune_y(x, 101, 5, 9u);
        kso_vline(c, x, y, 128 - y, true);
        kso_px(c, x, y - 1, true);
        kso_px(c, x, y + 3, false);
        if ((x & 3) == 0) kso_px(c, x, y + 8, false);
    }
    for (int x = 0; x < 64; x++) {
        int y = dw_dune_y(x, 117, 3, 17u);
        kso_vline(c, x, y, 128 - y, false);
        kso_px(c, x, y, true);
        if ((x & 3) == 1) kso_px(c, x, y + 4, true);
    }
}

/* Grains invert the local pixel so the cascade reads over sky and filled sand. */
static void dw_grains(kso_canvas_t *c, const kso_state_t *s, const dw_motion_t *m) {
    int dive = 0;
    if (m->head_x > 28) dive = (m->head_x - 28) / 3;
    if (dive > 12) dive = 12;
    int count = 8 + dive;

    int source_y = dw_worm_y(54, m->arc_height) - 6;
    int span = 116 - source_y;
    if (span < 8) span = 8;
    uint32_t cycle = s->now_ms / m->cycle_ms;

    for (int i = 0; i < count; i++) {
        uint32_t h = dw_hash((uint32_t)i + cycle * 19u);
        uint32_t period = 500u + (h & 7u) * 100u; /* 100 ms-quantized */
        uint32_t age = (s->now_ms % period + (h * 31u) % period) % period;
        int x = 44 + (int)(h % 20u);
        x += kso_sin32(s->now_ms / 200u + (uint32_t)i * 3u) * 2 / 127;
        int y = source_y + (int)(age * (uint32_t)span / period);
        kso_px(c, x, y, !kso_get_px(c, x, y));
        if ((h & 3u) == 0u) {
            kso_px(c, x + 1, y, !kso_get_px(c, x + 1, y));
        }
    }

    /* TEXTURE: a Bayer-dithered haze thickens around the dive point. */
    {
        int haze = 4 + dive * 2;
        if (haze > 16) haze = 16;
        for (int i = 0; i < 12; i++) {
            uint32_t h = dw_hash((uint32_t)i * 7u + cycle * 13u);
            int x = 40 + (int)(h % 22u);
            int y = source_y + 4 + (int)((h >> 8) % 12u);
            dither_px(c, x, y, haze, !kso_get_px(c, x, y));
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    dw_motion_t m = dw_motion_of(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    kso_fill_circle(c, 32, 44, 22, true);
    dw_back_dune(c);
    dw_surface_worm(c, &m);
    dw_foreground_dunes(c);
    dw_grains(c, s, &m);

    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, "SURFACE", true);
}

static int dw_tunnel_x(int y) {
    return 35 + kso_sin32((uint32_t)(y / 3) + 3u) * 13 / 127;
}

static void dw_cutaway_background(kso_canvas_t *c) {
    /* Sparse mineral flecks stay fixed while the body moves beneath them. */
    for (uint32_t i = 0; i < 34u; i++) {
        int x = (int)(dw_hash(i * 2u) & 63u);
        int y = 21 + (int)(dw_hash(i * 2u + 1u) % 87u);
        kso_px(c, x, y, true);
    }

    for (int y = 26; y <= 102; y += 8) {
        int len = ((y / 8) & 1) ? 3 : 5;
        kso_hline(c, 1, y, len, true);
    }

    for (int y = 22; y <= 106; y += 3) {
        int x = dw_tunnel_x(y);
        kso_px(c, x - 7, y, true);
        kso_px(c, x + 7, y + 1, true);
        if ((y & 3) == 0) kso_px(c, x, y + 2, true);
    }
}

static void dw_subsurface_worm(kso_canvas_t *c, const kso_state_t *s,
                               const dw_motion_t *m) {
    /* Eased descent: the head accelerates down the tunnel and decelerates
     * at the bottom (ease_in_out), matching the surface traverse. */
    int t = ease_in_out(progress256(m->head_phase, m->cycle_ms));
    int head_y = -12 + t * 200 / 256;
    /* Follow-through: the pressure ring lags the head by one frame. */
    uint32_t lag_ms = s->now_ms >= 100u ? s->now_ms - 100u : 0u;

    if (head_y >= 20 && head_y <= 108) {
        int hx = dw_tunnel_x(head_y);
        int pulse = (kso_sin32(lag_ms / 100u) + 127) / 64;
        int radius = 9 + m->energy / 2 + pulse;
        for (uint32_t i = 0; i < 8u; i++) {
            uint32_t phase = lag_ms / 100u + i * 4u;
            int dx = kso_sin32(phase) * radius / 127;
            int dy = kso_sin32(phase + 8u) * radius / 127;
            kso_px(c, hx + dx, head_y + dy, true);
        }
    }

    /* Tail first so each nearer segment overlaps the one behind it.
     * STAGGER: segment pairs ride the same eased descent 100 ms apart
     * (400 ms total, under the 500 ms cap) — an inchworm undulation
     * instead of a rigid train. */
    for (int i = DW_SEGMENTS - 1; i >= 1; i--) {
        uint32_t delay = (uint32_t)(i / 2) * 100u;
        uint32_t seg_phase =
            (m->head_phase + m->cycle_ms - delay) % m->cycle_ms;
        int seg_t = ease_in_out(progress256(seg_phase, m->cycle_ms));
        int y = -12 + seg_t * 200 / 256 - i * 7;
        if (y < 20 || y > 108) continue;
        int x = dw_tunnel_x(y);
        kso_fill_circle(c, x, y, 4, true);
        kso_hline(c, x - 3, y, 7, false);
        kso_px(c, x, y, true);
    }

    if (head_y >= 20 && head_y <= 108) {
        int hx = dw_tunnel_x(head_y);
        kso_fill_circle(c, hx, head_y, 6, true);
        kso_fill_circle(c, hx, head_y, 4, false);
        kso_fill_circle(c, hx, head_y, 2, true);
        kso_px(c, hx, head_y, false);
    }
}

static void dw_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    dw_motion_t m = dw_motion_of(s);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    dw_cutaway_background(c);
    dw_subsurface_worm(c, s, &m);

    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, "CUTAWAY", true);

    kso_fill_rect(c, 0, 109, 64, 19, false);
    kso_hline(c, 0, 109, 64, true);
    kso_draw_text(c, 2, 112, "WPM", true);
    dw_draw_u32(c, 26, 112, s->wpm);
    kso_draw_text(c, 2, 121, "LAYER", true);
    dw_draw_u32(c, 38, 121, s->layer);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
