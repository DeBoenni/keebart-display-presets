// Animation: balanced
/*
 * PoC 54 — "Dune Shield Deflection" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep
 * after 60 s. Every pixel is derived from the state snapshot. Recent typing
 * and WPM strengthen the dome and raise the emitter's field-strength column.
 *
 * Left:  an original hooded traveler on a dune ridge inside a sparse, broken
 *        dotted dome. Three cyclic darts/grains follow incoming dotted paths,
 *        flare at contact, and bend along curved deflection trails.
 * Right: an original emitter schematic with broken concentric rings, vane
 *        tabs selected by CTRL/SHIFT/ALT/GUI, a scanning contact, an 8-segment
 *        field column, lock alarms, and layer/last-key labels.
 *
 * Motion: ease-in/ease-out pair on the hero event. HERO: dart impact — the
 * incoming dart accelerates (ease_in) into the dome, a dim anticipation pip
 * marks the contact point 100 ms early, the flare fades through a 4x4 Bayer
 * dither, and the deflection trail ricochets out with ease_out, lingering
 * 100 ms past the flare (follow-through); the flare itself fades on
 * ease_in through the dither. SUPPORT: dome rings, emitter rings and the
 * orbit contact spin on 100 ms-quantized rates; the lock-alarm rays
 * alternate on a 100 ms per-lock stagger. TEXTURE: sand drift and the
 * traveler's scarf move on slow quantized sines. The three trails are
 * offset by 700 ms so their impacts never overlap — preserving exactly one
 * hero per frame. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define DOME_CX 32
#define DOME_CY 108
#define DEFLECT_MS 700u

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

/* Elapsed time as 0..256 progress over a 100 ms-quantized duration. */
static inline int progress256(uint32_t elapsed_ms, uint32_t duration_ms) {
    if (duration_ms == 0u || elapsed_ms >= duration_ms) return 256;
    return (int)(elapsed_ms * 256u / duration_ms);
}

typedef struct {
    int16_t start_x, start_y;
    int16_t hit_x, hit_y;
    int16_t control_x, control_y;
    int16_t end_x, end_y;
    uint16_t period_ms, offset_ms;
    uint8_t seed, grain;
} DuneTrail;

/* Start, impact, curve control, exit, period, offset, hash seed, grain flag. */
static const DuneTrail TRAILS[3] = {
    { 1, 28, 11, 67,  4, 66,  3, 92, 2200u,    0u, 3u, 0u },
    {63, 25, 52, 67, 60, 66, 61, 92, 2600u,  700u, 5u, 0u },
    {32, 15, 32, 50, 45, 43, 53, 60, 3000u, 1400u, 7u, 1u }
};

/* Original 16x36 hooded silhouette, row-major MSB-first, two bytes per row. */
static const uint8_t TRAVELER_MASK[] = {
    0x07, 0xe0, 0x0f, 0xf0, 0x1f, 0xf8, 0x1f, 0xf8,
    0x1f, 0xf8, 0x1f, 0xf8, 0x1f, 0xf8, 0x1f, 0xf8,
    0x0f, 0xf0, 0x0f, 0xf0, 0x1f, 0xf8, 0x3f, 0xfc,
    0x3f, 0xfc, 0x3f, 0xfc, 0x3f, 0xfc, 0x3f, 0xfc,
    0x3f, 0xfc, 0x3f, 0xfc, 0x3f, 0xfc, 0x3f, 0xfc,
    0x3f, 0xfc, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe,
    0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe,
    0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe,
    0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe, 0x7f, 0xfe
};

static const int8_t VANE_X[4] = {23, 45, 23, 3};
static const int8_t VANE_Y[4] = {17, 41, 65, 41};
static const char VANE_LABEL[4] = {'C', 'S', 'A', 'G'};
static const char LOCK_LABEL[4] = {'N', 'C', 'S', 'W'};

/* Typing energy 0..8; unsigned subtraction keeps idle timestamps wrap-safe. */
static int energy_of(const kso_state_t *s) {
    int e = (int)(s->wpm / 18u);
    uint32_t since = s->now_ms - s->last_press_ms;
    if (s->last_press_ms != 0u && since < 2400u) {
        e += 1 + (int)((2400u - since) / 600u);
    }
    if (s->mods != 0u) e += 1;
    if (e > 8) e = 8;
    return e;
}

static int lerp100(int a, int b, int t) {
    return a + (b - a) * t / 100;
}

/* Quadratic Bezier point for the outgoing path, with t in 0..100. */
static void deflect_point(const DuneTrail *tr, int t, int *x, int *y) {
    int u = 100 - t;
    *x = (u * u * tr->hit_x + 2 * u * t * tr->control_x
          + t * t * tr->end_x) / 10000;
    *y = (u * u * tr->hit_y + 2 * u * t * tr->control_y
          + t * t * tr->end_y) / 10000;
}

static void impact_star(kso_canvas_t *c, int x, int y, uint32_t age,
                        int energy, uint32_t seed) {
    int inner = 2 + energy / 4;
    /* Bayer fade: the flare thins out through the dither on ease_in (exits
     * accelerate away) as it ages. */
    int level = 16 - (ease_in(progress256(age, 400u)) * 16) / 256;
    if (level < 0) level = 0;
    if (level >= 8) kso_fill_circle(c, x, y, 1 + energy / 5, true);
    else dither_px(c, x, y, level, true);
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t dir = i * 4u + (seed & 3u);
        int dx = kso_sin32(dir);
        int dy = kso_sin32(dir + 8u);
        int outer = inner + 2 + (int)((i + age / 100u) & 1u);
        int x0 = x + dx * inner / 127;
        int y0 = y + dy * inner / 127;
        int x1 = x + dx * outer / 127;
        int y1 = y + dy * outer / 127;
        dither_px(c, x0, y0, level, true);
        dither_px(c, (x0 + x1) / 2, (y0 + y1) / 2, level, true);
        dither_px(c, x1, y1, level, true);
    }
}

/* Static dotted guides plus a moving head, impact flare, and curved trail. */
static void draw_trail(kso_canvas_t *c, const DuneTrail *tr,
                       uint32_t now_ms, int energy) {
    for (int j = 1; j < 10; j++) {
        if (((j + (int)tr->seed) & 1) == 0) {
            int t = j * 10;
            kso_px(c, lerp100(tr->start_x, tr->hit_x, t),
                   lerp100(tr->start_y, tr->hit_y, t), true);
        }
    }
    for (int j = 1; j <= 8; j++) {
        if ((j + (int)tr->seed) % 3 != 1) {
            int x, y;
            deflect_point(tr, j * 100 / 8, &x, &y);
            kso_px(c, x, y, true);
        }
    }

    uint32_t phase = (now_ms + tr->offset_ms) % tr->period_ms;
    /* Impact time quantized to a 100 ms frame boundary. */
    uint32_t hit_ms = ((uint32_t)tr->period_ms * 55u / 100u + 50u) / 100u * 100u;
    if (phase < hit_ms) {
        /* Anticipation: a dim pip marks the contact point 100 ms early. */
        if (phase + 100u >= hit_ms)
            dither_px(c, tr->hit_x, tr->hit_y, 6, true);
        /* Ease-in approach: the dart accelerates into the dome. */
        int t = ease_in(progress256(phase, hit_ms)) * 100 / 256;
        for (int tail = 2; tail >= 0; tail--) {
            int tt = t - tail * 8;
            if (tt < 0) continue;
            int x = lerp100(tr->start_x, tr->hit_x, tt);
            int y = lerp100(tr->start_y, tr->hit_y, tt);
            kso_px(c, x, y, true);
            if (tail == 0 && tr->grain == 0u) {
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y + 1, true);
            }
        }
        return;
    }

    uint32_t age = phase - hit_ms;
    if (age < 200u + (uint32_t)energy * 100u) {
        impact_star(c, tr->hit_x, tr->hit_y, age, energy, tr->seed);
    }
    /* Follow-through: the deflection trail lingers 100 ms past DEFLECT_MS. */
    if (age < DEFLECT_MS + 100u) {
        /* Ease-out deflection: fast ricochet, gentle settle. */
        int t = ease_out(progress256(age, DEFLECT_MS)) * 100 / 256;
        for (int tail = 5; tail >= 0; tail--) {
            int tt = t - tail * 9;
            if (tt < 0 || (tail != 0 && ((tail + (int)tr->seed) & 1) != 0)) {
                continue;
            }
            int x, y;
            deflect_point(tr, tt, &x, &y);
            kso_px(c, x, y, true);
            if (tail == 0 && tr->grain == 0u) kso_px(c, x + 1, y, true);
        }
    }
}

/* Two broken upper arcs; typing expands them and brightens every other dot. */
static void draw_dome(kso_canvas_t *c, uint32_t now_ms, int energy) {
    int rx = 28 + energy / 4;
    int ry = 58 + energy / 2;
    uint32_t dash_rate = 300u - (uint32_t)(energy / 3) * 100u;
    for (uint32_t ring = 0; ring < 2u; ring++) {
        int ring_rx = rx - (int)ring * 5;
        int ring_ry = ry - (int)ring * 7;
        for (uint32_t p = 0; p < 32u; p++) {
            int cs = kso_sin32(p + 8u);
            if (cs < 0) continue;
            if ((p + ring * 3u) % 9u == 0u) continue;
            if ((p + now_ms / dash_rate + ring) % 4u == 0u) continue;
            int x = DOME_CX + kso_sin32(p) * ring_rx / 127;
            int y = DOME_CY - cs * ring_ry / 127;
            kso_px(c, x, y, true);
            if (energy >= 5 && (p & 1u) == 0u) kso_px(c, x + 1, y, true);
        }
    }
    kso_vline(c, 3, 105, 7, true);
    kso_vline(c, 60, 105, 7, true);
    kso_px(c, 2, 104, true);
    kso_px(c, 61, 104, true);
}

/* Hash-placed sand; the sine controls drift rather than random placement. */
static void draw_sand(kso_canvas_t *c, uint32_t now_ms, int energy) {
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = (int)((h >> 24) % 64u);
        int y = i < 6u ? 110 + (int)((h >> 16) % 8u)
                       : 16 + (int)((h >> 16) % 82u);
        int drift = kso_sin32(now_ms / 200u + i * 4u) * (2 + energy / 2) / 127;
        if ((i + now_ms / 200u) % 5u != 0u) kso_px(c, x + drift, y, true);
    }
}

static void draw_traveler(kso_canvas_t *c, uint32_t now_ms, int energy) {
    kso_blit_mask(c, 24, 83, 16, 36, TRAVELER_MASK, true);

    /* Cleared face, belt, and long folds keep the small silhouette readable. */
    kso_fill_circle(c, 32, 89, 3, false);
    kso_px(c, 30, 89, true);
    kso_px(c, 34, 89, true);
    kso_hline(c, 27, 102, 11, false);
    kso_fill_rect(c, 31, 101, 3, 3, true);
    kso_line(c, 29, 106, 27, 116, false);
    kso_line(c, 35, 106, 38, 116, false);
    kso_px(c, 25, 118, false);
    kso_px(c, 38, 118, false);
    kso_fill_rect(c, 27, 118, 4, 2, true);
    kso_fill_rect(c, 34, 118, 4, 2, true);

    /* A small geometric scarf moves more vigorously with typing energy. */
    int sway = kso_sin32(now_ms / 200u) * (1 + energy / 2) / 127;
    kso_line(c, 38, 96, 43 + sway, 98, true);
    kso_line(c, 43 + sway, 98, 41 + sway, 103, true);
}

static void draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u), '\0'
    };
    kso_draw_text_centered(c, 32, 121, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = energy_of(s);
    kso_draw_text_centered(c, 32, 2, "SHIELD", true);
    draw_sand(c, s->now_ms, energy);
    draw_dome(c, s->now_ms, energy);
    for (uint32_t i = 0; i < 3u; i++) {
        draw_trail(c, &TRAILS[i], s->now_ms, energy);
    }

    kso_line(c, 0, 119, 15, 117, true);
    kso_line(c, 15, 117, 30, 119, true);
    kso_line(c, 30, 119, 47, 117, true);
    kso_line(c, 47, 117, 63, 119, true);
    draw_traveler(c, s->now_ms, energy);
    draw_wpm(c, s->wpm);
}

/* Dotted spokes tie the four modifier-selected vane tabs to the core. */
static void draw_spokes(kso_canvas_t *c) {
    for (int i = 0; i < 4; i++) {
        for (int j = 2; j < 10; j += 2) {
            int t = j * 10;
            kso_px(c, lerp100(23, VANE_X[i], t),
                   lerp100(41, VANE_Y[i], t), true);
        }
    }
}

static void emitter_ring(kso_canvas_t *c, int rx, int ry, uint32_t ring,
                         uint32_t now_ms, int energy) {
    uint32_t rate = 300u - (uint32_t)(energy / 3) * 100u;
    uint32_t spin = now_ms / rate + ring * 3u;
    int pulse = kso_sin32(now_ms / 200u + ring * 4u) * (energy / 2) / 127;
    rx += pulse;
    ry += pulse;
    for (uint32_t p = 0; p < 32u; p++) {
        uint32_t q = p + spin;
        if ((q + ring * 3u) % 11u < 2u) continue;
        if ((q + now_ms / 100u) % 3u == 0u) continue;
        int x = 23 + kso_sin32(q) * rx / 127;
        int y = 41 + kso_sin32(q + 8u) * ry / 127;
        kso_px(c, x, y, true);
        if (energy >= 6 && (p & 1u) == 0u) kso_px(c, x + 1, y, true);
    }
}

static void draw_vane_tabs(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 4; i++) {
        bool active = (s->mods & (uint8_t)(1u << i)) != 0u;
        int x = VANE_X[i] - 3;
        int y = VANE_Y[i] - 4;
        char label[2] = {VANE_LABEL[i], '\0'};
        if (active) kso_fill_rect(c, x, y, 7, 9, true);
        else kso_rect(c, x, y, 7, 9, true);
        kso_draw_text(c, x + 1, y + 1, label, !active);
    }
}

static void draw_emitter(kso_canvas_t *c, const kso_state_t *s, int energy) {
    draw_spokes(c);
    emitter_ring(c, 20, 20, 0u, s->now_ms, energy);
    emitter_ring(c, 14, 14, 1u, s->now_ms, energy);
    emitter_ring(c, 8, 8, 2u, s->now_ms, energy);

    int core_r = 3 + energy / 2;
    kso_line(c, 23, 41 - core_r, 23 + core_r, 41, true);
    kso_line(c, 23 + core_r, 41, 23, 41 + core_r, true);
    kso_line(c, 23, 41 + core_r, 23 - core_r, 41, true);
    kso_line(c, 23 - core_r, 41, 23, 41 - core_r, true);
    kso_fill_circle(c, 23, 41, energy >= 6 ? 2 : 1, true);

    /* A bright contact and two tail dots orbit the outer broken ring. */
    uint32_t orbit_rate = 300u - (uint32_t)(energy / 3) * 100u;
    uint32_t phase = s->now_ms / orbit_rate + 3u;
    for (int tail = 2; tail >= 0; tail--) {
        uint32_t q = phase - (uint32_t)tail;
        int x = 23 + kso_sin32(q) * 20 / 127;
        int y = 41 + kso_sin32(q + 8u) * 20 / 127;
        kso_px(c, x, y, true);
        if (tail == 0) kso_px(c, x + 1, y + 1, true);
    }
    draw_vane_tabs(c, s);
}

static void draw_field_column(kso_canvas_t *c, int energy) {
    kso_round_rect(c, 52, 13, 10, 60, 2, true);
    kso_draw_text(c, 55, 16, "F", true);
    for (int i = 0; i < 8; i++) {
        int y = 66 - i * 6;
        if (i < energy) kso_fill_rect(c, 55, y, 5, 4, true);
        else kso_px(c, 57, y + 1, true);
    }
}

static void draw_lock_alarms(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 75, "LOCK ALARM", true);
    for (int i = 0; i < 4; i++) {
        bool active = (s->locks & (uint8_t)(1u << i)) != 0u;
        int x = 2 + i * 16;
        char label[2] = {LOCK_LABEL[i], '\0'};
        if (active) kso_fill_rect(c, x, 85, 12, 11, true);
        else kso_rect(c, x, 85, 12, 11, true);
        kso_draw_text(c, x + 4, 87, label, !active);
        if (active) {
            int ray = ((s->now_ms / 100u + (uint32_t)i) & 1u) != 0u ? 2 : 3;
            kso_px(c, x + 2, 85 - ray, true);
            kso_px(c, x + 9, 85 - ray, true);
            kso_px(c, x + 5, 84 - ray, true);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = energy_of(s);
    const char *layer = s->layer_name[0] != '\0' ? s->layer_name : "-";
    const char *key = s->last_key[0] != '\0' ? s->last_key : "-";
    kso_draw_text_centered(c, 32, 2, "EMITTER", true);
    draw_emitter(c, s, energy);
    draw_field_column(c, energy);
    draw_lock_alarms(c, s);
    kso_draw_text(c, 2, 99, "LAYER", true);
    kso_draw_marquee_centered(c, 2, 60, 108, layer, s->now_ms, true);
    kso_draw_text(c, 2, 119, "KEY", true);
    kso_draw_marquee_centered(c, 23, 39, 119, key, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
