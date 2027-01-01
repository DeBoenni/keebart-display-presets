// Animation: balanced
/*
 * PoC 930 — "Press Garden" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a windowsill garden grown from cumulative keypresses. The
 * renderer is stateless and deterministic from the state snapshot and now_ms;
 * typing energy opens the flower, while sine-driven stems, seeds and wings
 * supply motion without storing a simulation between frames.
 *
 * Left:  a trapezoid pot, a stem whose height follows left_presses, and
 *        quantized ellipse leaves at 100, 500 and 1000 presses. A small sun
 *        and pollen motes keep the windowsill alive at every growth stage.
 * Right: a layer-selected flower (different petal counts and shapes), with
 *        petals opening from WPM and recent presses. right_presses raises the
 *        stem; a triangle-winged butterfly loops above it and hashed seed
 *        pixels drift on sine paths.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the press bloom decays on an ease_out curve (fast attack,
 *     gentle 1800ms tail) instead of a flat +4 step; all drift is sinusoidal
 *     (naturally eased). Petals sample the bloom energy 100ms apart (cap
 *     500ms), so the flower opens as a staggered ripple around the head —
 *     the follow-through of each press.
 *   Layers: HERO = the flower bloom (press-reactive, eased, staggered);
 *     SUPPORT = the butterfly loop and stem sway; TEXTURE = pollen motes
 *     and drifting seeds, now Bayer-dithered twinkles, plus the sun rays.
 *   Timing: stem sway 140->100ms, sun 220->200ms, pollen 260/340->300/400ms,
 *     butterfly flap 85->100ms, loop 180->200ms, flower turn 420->400ms,
 *     seeds 260/390->300/400ms — all multiples of 100ms.
 */
#include "oled_canvas.h"

#define LEFT_BASE_Y 92
#define RIGHT_BASE_Y 109
#define RIGHT_MAX_STEM 53

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */

static int iabs(int v) {
    return v < 0 ? -v : v;
}

/* Deterministic 8-bit hash used only for fixed placement, never for state. */
static uint32_t garden_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* WPM gives a baseline; a recent, non-future press adds a bloom that decays
 * on an ease_out curve (fast attack, gentle 1800ms tail). `delay_ms` lets
 * petals sample older energy for the staggered bloom ripple. */
static int typing_energy(const kso_state_t *s, uint32_t delay_ms) {
    int energy = (int)(s->wpm / 16u);
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms + delay_ms;
        if (since < 1800u) {
            int p = (int)(since * 256u / 1800u);
            energy += 4 * (256 - ease_out(p)) / 256;
        }
    }
    if (energy > 8) energy = 8;
    return energy;
}

/* Unsigned decimal, no padding and no library allocation. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Filled integer ellipse; all radii are small and deliberately bounded. */
static void ellipse_fill(kso_canvas_t *c, int cx, int cy, int rx, int ry, bool on) {
    if (rx <= 0 || ry <= 0) {
        kso_px(c, cx, cy, on);
        return;
    }
    for (int dy = -ry; dy <= ry; dy++) {
        for (int dx = -rx; dx <= rx; dx++) {
            if (dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry) {
                kso_px(c, cx + dx, cy + dy, on);
            }
        }
    }
}

/* A pointed petal/leaf silhouette, distinct from the round ellipse. */
static void diamond_fill(kso_canvas_t *c, int cx, int cy, int rx, int ry, bool on) {
    if (rx <= 0 || ry <= 0) {
        kso_px(c, cx, cy, on);
        return;
    }
    for (int dy = -ry; dy <= ry; dy++) {
        int hw = rx * (ry - iabs(dy)) / ry;
        kso_hline(c, cx - hw, cy + dy, 2 * hw + 1, on);
    }
}

/* The same curved stem is used by both halves; row zero is the pot/soil end. */
static int stem_x(uint32_t now_ms, int row, int height) {
    int amplitude = height / 9;
    int safe_height = height > 0 ? height : 1;
    if (amplitude > 6) amplitude = 6;
    if (amplitude < 1) amplitude = 1;
    int bend = kso_sin32(now_ms / 100u + (uint32_t)(row / 12));
    return 32 + (bend * row / safe_height) * amplitude / 127;
}

static int grow_stem(kso_canvas_t *c, uint32_t now_ms, int base_y, int height) {
    for (int row = 0; row <= height; row++) {
        int x = stem_x(now_ms, row, height);
        kso_px(c, x, base_y - row, true);
        if ((row % 4) == 0) kso_px(c, x + 1, base_y - row, true);
    }
    return stem_x(now_ms, height, height);
}

/* One attached pair of small ellipse leaves, with a cleared central vein. */
static void leaf_pair(kso_canvas_t *c, uint32_t now_ms, int base_y,
                      int height, int row, int size) {
    if (row < 2 || row > height - 2) return;
    int y = base_y - row;
    int sx = stem_x(now_ms, row, height);
    int rx = size + 2;
    int ry = size;
    int spread = rx + 2;
    int lx = sx - spread;
    int rx_x = sx + spread;
    int ly = y - size / 2;
    kso_line(c, sx, y, lx, ly, true);
    kso_line(c, sx, y, rx_x, ly, true);
    ellipse_fill(c, lx, ly, rx, ry, true);
    ellipse_fill(c, rx_x, ly, rx, ry, true);
    kso_line(c, lx - rx + 1, ly, lx + rx - 1, ly, false);
    kso_line(c, rx_x - rx + 1, ly, rx_x + rx - 1, ly, false);
}

static int left_stem_height(uint32_t presses) {
    uint32_t p = presses > 1500u ? 1500u : presses;
    int height = 18 + (int)(p / 25u);
    if (height > 64) height = 64;
    return height;
}

static int leaf_stage(uint32_t presses) {
    if (presses >= 1000u) return 3;
    if (presses >= 500u) return 2;
    if (presses >= 100u) return 1;
    return 0;
}

static const char *stage_name(int stage) {
    switch (stage) {
        case 1: return "LEAF";
        case 2: return "BUSH";
        case 3: return "BLOOM";
        default: return "SPROUT";
    }
}

static void draw_pot(kso_canvas_t *c) {
    /* Trapezoid outline and a dark soil seam. */
    kso_hline(c, 15, LEFT_BASE_Y, 34, true);
    kso_line(c, 15, LEFT_BASE_Y, 21, 112, true);
    kso_line(c, 48, LEFT_BASE_Y, 42, 112, true);
    kso_hline(c, 21, 112, 22, true);
    kso_hline(c, 18, 96, 28, true);
    kso_line(c, 25, 101, 27, 109, true);
    kso_line(c, 39, 101, 37, 109, true);
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t h = garden_hash(i + 11u);
        int x = 19 + (int)(h % 26u);
        int y = 97 + (int)((h >> 3) % 3u);
        kso_px(c, x, y, true);
    }
}

static void left_air(kso_canvas_t *c, uint32_t now_ms) {
    /* A small sun with eight sine-positioned rays. */
    kso_fill_circle(c, 54, 21, 4, true);
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t phase = now_ms / 200u + i * 4u;
        int dx = kso_sin32(phase + 8u);
        int dy = kso_sin32(phase);
        kso_line(c, 54 + dx * 5 / 127, 21 + dy * 5 / 127,
                 54 + dx * 8 / 127, 21 + dy * 8 / 127, true);
    }
    /* Fixed hash positions, gentle sine drift, Bayer-dithered twinkle:
     * no random or persistent state. */
    for (uint32_t i = 0; i < 5u; i++) {
        uint32_t hx = garden_hash(i * 2u + 31u);
        uint32_t hy = garden_hash(i * 2u + 32u);
        int x = 3 + (int)(hx % 58u);
        int y = 27 + (int)(hy % 53u);
        int dx = kso_sin32(now_ms / 300u + i * 5u) * 3 / 127;
        int dy = kso_sin32(now_ms / 400u + i * 3u + 8u) * 4 / 127;
        int level = 8 + kso_sin32(now_ms / 500u + i * 7u) * 8 / 127;
        if (bayer_on(x + dx, y + dy, level)) kso_px(c, x + dx, y + dy, true);
    }
}

static int species_for_layer(uint8_t layer) {
    return (int)(layer % 4u);
}

static int species_petals(int species) {
    switch (species) {
        case 0: return 8; /* daisy */
        case 1: return 5; /* tulip */
        case 2: return 6; /* lotus */
        default: return 4; /* star */
    }
}

static const char *species_name(int species) {
    switch (species) {
        case 0: return "DAISY";
        case 1: return "TULIP";
        case 2: return "LOTUS";
        default: return "STAR";
    }
}

static int right_stem_height(uint32_t presses) {
    uint32_t p = presses > 1200u ? 1200u : presses;
    int height = 44 + (int)(p / 60u);
    if (height > RIGHT_MAX_STEM) height = RIGHT_MAX_STEM;
    return height;
}

static void draw_petal(kso_canvas_t *c, int species, int x, int y, int energy) {
    int r = 2 + energy / 2;
    switch (species) {
        case 0:
            kso_fill_circle(c, x, y, r + 1, true);
            break;
        case 1:
            ellipse_fill(c, x, y, r, r + 2, true);
            break;
        case 2:
            diamond_fill(c, x, y, r + 2, r, true);
            break;
        default:
            diamond_fill(c, x, y, r + 2, r + 2, true);
            break;
    }
}

static void draw_flower(kso_canvas_t *c, const kso_state_t *s,
                        int cx, int cy) {
    int species = species_for_layer(s->layer);
    int petals = species_petals(species);
    uint32_t turn = s->now_ms / 400u + (uint32_t)species * 3u;
    for (int i = 0; i < petals; i++) {
        /* staggered bloom: each petal samples the press energy 100ms apart
         * (cap 500ms), so the flower opens as a ripple, not all at once */
        int e_i = typing_energy(s, (uint32_t)(i % 5) * 100u);
        int distance = 6 + e_i;
        uint32_t phase = turn + (uint32_t)i * 32u / (uint32_t)petals;
        int dx = kso_sin32(phase + 8u);
        int dy = kso_sin32(phase);
        int px = cx + dx * distance / 127;
        int py = cy + dy * distance / 127;
        kso_line(c, cx, cy, px, py, true);
        draw_petal(c, species, px, py, e_i);
    }
    /* A cleared ring and a small seed head keep the centre legible. */
    kso_fill_circle(c, cx, cy, 4, false);
    kso_fill_circle(c, cx, cy, 2, true);
    kso_px(c, cx - 1, cy - 1, false);
    kso_px(c, cx + 1, cy + 1, false);
}

/* One triangular wing: inner point at the body, outer edge at +/-spread. */
static void wing_triangle(kso_canvas_t *c, int cx, int cy, int direction,
                          int spread, int height) {
    if (spread < 1) spread = 1;
    if (height < 1) height = 1;
    for (int dy = -height; dy <= height; dy++) {
        int inner = cx + direction * (spread * iabs(dy) / height);
        int outer = cx + direction * spread;
        int x0 = inner < outer ? inner : outer;
        kso_hline(c, x0, cy + dy, iabs(outer - inner) + 1, true);
    }
}

static void butterfly(kso_canvas_t *c, int cx, int cy, uint32_t now_ms) {
    int flap = kso_sin32(now_ms / 100u);
    int spread = 2 + (flap + 127) * 6 / 254;
    int wing_height = 2 + spread / 2;
    wing_triangle(c, cx, cy, -1, spread, wing_height);
    wing_triangle(c, cx, cy, 1, spread, wing_height);
    kso_vline(c, cx, cy - 3, 7, true);
    kso_px(c, cx - 1, cy - 4, true);
    kso_px(c, cx + 1, cy - 4, true);
}

static void drifting_seeds(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t hx = garden_hash(i * 2u + 1u);
        uint32_t hy = garden_hash(i * 2u + 2u);
        int x = (int)(hx % 64u);
        int y = 20 + (int)(hy % 76u);
        int dx = kso_sin32(now_ms / 300u + i * 3u) * 4 / 127;
        int dy = kso_sin32(now_ms / 400u + i * 5u + 8u) * 5 / 127;
        int level = 10 + kso_sin32(now_ms / 600u + i * 9u) * 6 / 127;
        if (bayer_on(x + dx, y + dy, level)) kso_px(c, x + dx, y + dy, true);
        if ((hx & 3u) == 0u && bayer_on(x + dx + 1, y + dy, level))
            kso_px(c, x + dx + 1, y + dy, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int stage = leaf_stage(s->left_presses);
    int height = left_stem_height(s->left_presses);
    kso_draw_text_centered(c, 32, 2, "GARDEN", true);
    kso_draw_text_centered(c, 32, 11, stage_name(stage), true);
    left_air(c, s->now_ms);
    draw_pot(c);

    int tip_x = grow_stem(c, s->now_ms, LEFT_BASE_Y, height);
    /* Cotyledons are present immediately; later pairs are threshold-gated. */
    leaf_pair(c, s->now_ms, LEFT_BASE_Y, height, height * 30 / 100, 1);
    if (stage >= 1) {
        leaf_pair(c, s->now_ms, LEFT_BASE_Y, height, height * 55 / 100, 2);
    }
    if (stage >= 2) {
        leaf_pair(c, s->now_ms, LEFT_BASE_Y, height, height * 75 / 100, 3);
    }
    if (stage >= 3) {
        leaf_pair(c, s->now_ms, LEFT_BASE_Y, height, height * 90 / 100, 4);
    }
    kso_fill_circle(c, tip_x, LEFT_BASE_Y - height - 2, stage >= 2 ? 2 : 1, true);

    kso_hline(c, 4, 115, 56, true);
    kso_hline(c, 9, 117, 46, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_u32(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int species = species_for_layer(s->layer);
    int height = right_stem_height(s->right_presses);
    int flower_y = RIGHT_BASE_Y - height;
    const char *layer_name = s->layer_name[0] ? s->layer_name : "BASE";

    drifting_seeds(c, s->now_ms);
    int flower_x = grow_stem(c, s->now_ms, RIGHT_BASE_Y, height);
    leaf_pair(c, s->now_ms, RIGHT_BASE_Y, height, height * 30 / 100, 1);
    leaf_pair(c, s->now_ms, RIGHT_BASE_Y, height, height * 65 / 100, 2);
    draw_flower(c, s, flower_x, flower_y);

    /* A slow sine loop, with wing area continuously driven by another sine. */
    uint32_t loop = s->now_ms / 200u;
    int bx = 32 + kso_sin32(loop) * 22 / 127;
    int by = 30 + kso_sin32(loop + 8u) * 8 / 127;
    butterfly(c, bx, by, s->now_ms);

    kso_draw_text_centered(c, 32, 2, species_name(species), true);
    kso_draw_text_centered(c, 32, 11, layer_name, true);
    kso_hline(c, 3, 112, 58, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_u32(c, 26, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
