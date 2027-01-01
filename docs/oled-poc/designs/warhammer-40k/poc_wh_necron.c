// Animation: balanced
/*
 * PoC 55 — "Necron Pylon" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and
 * sleep after 60 s. All motion and energy are derived from the state snapshot;
 * there is no retained simulation state. Typing charges the arcs, while a
 * four-second clock produces a short, localized discharge. Modifier keys add
 * deterministic phase-glitch offsets. All artwork is original geometry.
 *
 * Motion: ease-out on the charge surge and discharge ring; ease-in on the
 * afterglow fade; Bayer dither for the afterglow. HERO: the 4 s discharge
 * cycle — arcs flash in a traveling 100 ms stagger around the node triangle
 * (cap 500 ms), the obelisk seam surges, and a radial discharge blooms on
 * an eased ring. Anticipation: during the frame before each cycle the nodes
 * pull 1 px inward and the seam dims (counter-move). Follow-through: a
 * Bayer afterglow ring settles 100 ms after the flash core ends; arcs sample
 * the charge surge 100 ms late. TEXTURE: dust twinkle and node orbits
 * (continuous loops). Beat durations are multiples of 100 ms.
 *
 * Left:  a tall angular obelisk with three orbiting nodes. Jagged, dithered
 *        arcs join the nodes and brighten with typing energy; the pylon
 *        discharges in a radial flash at the start of each four-second cycle.
 * Right: an original thin-limbed robot warrior holding a rod staff. Its staff
 *        tip has an animated dither halo, and a segmented PHASE gauge shows
 *        the current typing energy.
 */
#include "oled_canvas.h"

#define NP_CYCLE_MS       4000u
#define NP_FLASH_MS        300u
#define NP_NODE_COUNT        3
#define NP_ARC_STEPS         8
#define NP_ENERGY_MAX        8
#define NP_WARRIOR_W         8
#define NP_WARRIOR_H        22

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits and fade-outs. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

typedef struct {
    int x;
    int y;
} np_point_t;

/* Original 7x7 diamond-node mask, row-major and MSB-first. */
static const uint8_t NP_NODE_MASK[7] = {
    0x10u, 0x38u, 0x7cu, 0xfe, 0x7cu, 0x38u, 0x10u
};

/* Original 8x22 geometric warrior mask: crested head and narrow torso. */
static const uint8_t NP_WARRIOR_MASK[NP_WARRIOR_H] = {
    0x18u, 0x3cu, 0x7eu, 0xffu, 0xffu, 0xffu, 0xe7u, 0x7eu,
    0x3cu, 0x18u, 0x3cu, 0x7eu, 0xffu, 0xffu, 0xe7u, 0xe7u,
    0xffu, 0x7eu, 0x7eu, 0x3cu, 0x3cu, 0x18u
};

static uint32_t np_hash(uint32_t n) {
    return n * 2654435761u + 97u;
}

static int np_abs(int v) {
    return v < 0 ? -v : v;
}

/* WPM supplies a baseline; a recent press adds a short charging surge.
 * The surge decays on an ease-out curve; lag_ms samples it late so trailing
 * layers settle one frame after the hero (follow-through). */
static int np_energy(const kso_state_t *s, uint32_t lag_ms) {
    int energy = (int)(s->wpm / 16u);
    uint32_t age = s->now_ms - s->last_press_ms - lag_ms;
    if (s->last_press_ms != 0u && age < 1800u) {
        energy += 1 + ease_out((int)((1800u - age) * 256u / 1800u)) / 64;
    }
    if (energy > NP_ENERGY_MAX) energy = NP_ENERGY_MAX;
    return energy;
}

static int np_mod_level(uint8_t mods) {
    int level = 0;
    if ((mods & KSO_MOD_CTRL) != 0u) level++;
    if ((mods & KSO_MOD_SHIFT) != 0u) level++;
    if ((mods & KSO_MOD_ALT) != 0u) level++;
    if ((mods & KSO_MOD_GUI) != 0u) level++;
    return level;
}

/* A bounded, deterministic displacement; zero mods means perfectly stable. */
static int np_glitch(const kso_state_t *s, uint32_t salt) {
    int level = np_mod_level(s->mods);
    if (level == 0) return 0;

    uint32_t tick = s->now_ms / 60u;
    int wave = kso_sin32(tick + salt) * level / 127;
    int step = (np_hash(tick * 31u + salt) & 0x100u) != 0u ? level : -level;
    int offset = wave + step;
    if (offset > 3) offset = 3;
    if (offset < -3) offset = -3;
    return offset;
}

/* Sparse hash-placed dust with a sine twinkle, never a random runtime source. */
static void np_dust(kso_canvas_t *c, uint32_t now_ms, uint32_t salt,
                    int top, int bottom) {
    int span = bottom - top;
    if (span <= 0) return;
    for (uint32_t i = 0u; i < 12u; i++) {
        uint32_t h = np_hash(i * 2654435761u + salt);
        int x = (int)((h >> 24) & 63u);
        int y = top + (int)((h >> 16) % (uint32_t)span);
        if (kso_sin32(now_ms / 170u + i * 4u + salt) > -100) {
            kso_px(c, x, y, true);
            if (kso_sin32(now_ms / 170u + i * 4u + salt) > 115) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
            }
        }
    }
}

/* Integer midpoint ring for the discharge wave. */
static void np_ring(kso_canvas_t *c, int cx, int cy, int radius) {
    if (radius <= 0) {
        kso_px(c, cx, cy, true);
        return;
    }
    int x = radius;
    int y = 0;
    int err = 1 - radius;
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

/* Bresenham line with a hash threshold: density is 0..255, not a grey value. */
static void np_dither_line(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                           uint32_t seed, uint32_t density) {
    int dx = np_abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -np_abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        uint32_t h = np_hash(seed + (uint32_t)x0 * 17u + (uint32_t)y0 * 31u);
        if ((h >> 24) < density || density == 255u) {
            kso_px(c, x0, y0, true);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/* One cracked arc, with hashed perpendicular jitter and sine crackle. */
static void np_arc(kso_canvas_t *c, np_point_t a, np_point_t b, int energy,
                   uint32_t tick, uint32_t salt, int glitch, bool flash) {
    int dx = b.x - a.x;
    int dy = b.y - a.y;
    int length = np_abs(dx) + np_abs(dy);
    if (length == 0) return;

    int previous_x = a.x;
    int previous_y = a.y;
    int amplitude = 2 + energy / 2;
    uint32_t density = (uint32_t)(64 + energy * 22 + (flash ? 40 : 0));
    if (density > 255u) density = 255u;

    for (int j = 1; j <= NP_ARC_STEPS; j++) {
        int x = a.x + dx * j / NP_ARC_STEPS;
        int y = a.y + dy * j / NP_ARC_STEPS;
        if (j == NP_ARC_STEPS) {
            x = b.x;
            y = b.y;
        } else {
            uint32_t h = np_hash(tick * 13u + (uint32_t)j * 37u + salt);
            int jag = (int)((h >> 24) % (uint32_t)(2 * amplitude + 1)) - amplitude;
            int wave = kso_sin32(tick + (uint32_t)j * 3u + salt) *
                       (1 + energy / 3) / 127;
            int offset = jag + wave;
            x += (-dy) * offset / length + glitch;
            y += dx * offset / length - glitch / 2;
        }
        np_dither_line(c, previous_x, previous_y, x, y,
                       tick * 19u + (uint32_t)j * 43u + salt, density);
        previous_x = x;
        previous_y = y;
    }
}

static void np_node_position(const kso_state_t *s, int index, int gx, int gy,
                             int contract, np_point_t *point) {
    uint32_t phase = s->now_ms / 125u + (uint32_t)index * 11u;
    /* contract is the 1-frame anticipation pull-in before a discharge. */
    point->x = 32 + gx + kso_sin32(phase + 8u) * (23 - contract) / 127;
    point->y = 63 + gy + kso_sin32(phase) * (32 - contract * 2) / 127;
}

static void np_draw_node(kso_canvas_t *c, np_point_t point, uint32_t now_ms,
                         int index, int energy) {
    kso_blit_mask(c, point.x - 3, point.y - 3, 7, 7, NP_NODE_MASK, true);
    kso_fill_circle(c, point.x, point.y, 1, false);
    if (energy >= 5 || kso_sin32(now_ms / 95u + (uint32_t)index * 5u) > 0) {
        kso_fill_circle(c, point.x, point.y, 1, true);
    }
}

/* Stepped, faceted monolith with a dark channel and an energized center seam. */
static void np_obelisk(kso_canvas_t *c, int cx, int top, int energy,
                       uint32_t now_ms, bool flash, bool antic) {
    const int height = 78;
    for (int row = 0; row < height; row++) {
        int half;
        if (row < 12) {
            half = row * 7 / 12;
        } else if (row < 58) {
            half = 7 + (row / 9) % 2;
        } else {
            half = 8 + (row - 58) / 5;
        }
        kso_hline(c, cx - half, top + row, half * 2 + 1, true);
    }

    /* Cleared diagonal facets and side rails keep the silhouette angular. */
    kso_line(c, cx, top + 2, cx - 6, top + 17, false);
    kso_line(c, cx, top + 2, cx + 6, top + 17, false);
    kso_line(c, cx - 6, top + 18, cx - 6, top + 61, false);
    kso_line(c, cx + 6, top + 18, cx + 6, top + 61, false);
    kso_line(c, cx - 6, top + 62, cx - 9, top + 76, false);
    kso_line(c, cx + 6, top + 62, cx + 9, top + 76, false);
    kso_hline(c, cx - 5, top + 29, 11, false);
    kso_hline(c, cx - 5, top + 51, 11, false);

    /* The center channel is dark until energy fills it with ordered sparks. */
    kso_fill_rect(c, cx - 1, top + 14, 3, 59, false);
    for (int y = top + 14; y < top + 73; y++) {
        uint32_t h = np_hash((uint32_t)y * 23u + now_ms / 80u);
        uint32_t density = (uint32_t)(58 + energy * 24 + (flash ? 80 : 0)
                                      - (antic ? 30 : 0));
        if (flash || (h >> 24) < density) kso_px(c, cx, y, true);
        if (energy >= 6 && ((y + (int)(now_ms / 100u)) & 1) == 0) {
            kso_px(c, cx - 1, y, true);
        }
    }

    /* Three original geometric glyphs, not a reproduced faction insignia. */
    kso_fill_rect(c, cx - 3, top + 20, 7, 2, true);
    kso_px(c, cx, top + 18, true);
    kso_px(c, cx - 2, top + 24, true);
    kso_px(c, cx + 2, top + 24, true);
    kso_hline(c, cx - 3, top + 40, 7, true);
    kso_hline(c, cx - 2, top + 43, 5, true);

    /* Broad stepped footing anchors the tall shape. */
    kso_fill_rect(c, cx - 12, top + 78, 25, 3, true);
    kso_fill_rect(c, cx - 15, top + 81, 31, 3, true);
    kso_hline(c, cx - 17, top + 85, 35, true);
}

/* A bright but bounded flash: solid core, expanding ring, and sine rays. */
static void np_discharge(kso_canvas_t *c, int cx, int cy, uint32_t age,
                         int energy) {
    if (age >= NP_FLASH_MS + 100u) return;
    if (age >= NP_FLASH_MS) {
        /* Follow-through: a Bayer afterglow ring settles one frame after
         * the flash core ends. */
        int p = (int)((age - NP_FLASH_MS) * 256u / 100u);
        int radius = 23 + ease_out(p) * 6 / 256;
        int opacity = 8 - ease_in(p) * 8 / 256;
        for (uint32_t a = 0; a < 32u; a++) {
            int x = cx + kso_sin32(a + 8u) * radius / 127;
            int y = cy + kso_sin32(a) * radius / 127;
            if (bayer_lit(x, y, opacity)) kso_px(c, x, y, true);
        }
        return;
    }
    int core = 2 + energy / 2 + (age < 100u ? 2 : 0);
    /* Ease-out expansion: the discharge ring decelerates as it grows. */
    int radius = 5 + ease_out((int)(age * 256u / NP_FLASH_MS)) * 18 / 256;
    kso_fill_circle(c, cx, cy, core, true);
    np_ring(c, cx, cy, radius);

    for (uint32_t i = 0u; i < 12u; i++) {
        uint32_t phase = i * 3u;
        int dx = kso_sin32(phase + 8u);
        int dy = kso_sin32(phase);
        int inner = core + 1;
        int outer = radius + 4 + (int)(i & 1u) * 3;
        kso_line(c, cx + dx * inner / 127, cy + dy * inner / 127,
                 cx + dx * outer / 127, cy + dy * outer / 127, true);
    }

    /* A sparse outer halo makes the flash read as a discharge, not a fill. */
    for (int dy = -radius - 3; dy <= radius + 3; dy++) {
        for (int dx = -radius - 3; dx <= radius + 3; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= radius * radius || d2 > (radius + 3) * (radius + 3)) continue;
            uint32_t h = np_hash((uint32_t)(dx + 40) * 11u +
                                 (uint32_t)(dy + 40) * 17u + age);
            if ((h >> 24) < (uint32_t)(70 + energy * 12)) {
                kso_px(c, cx + dx, cy + dy, true);
            }
        }
    }
}

static void np_draw_wpm(kso_canvas_t *c, int cx, int y, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, cx, y, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int energy = np_energy(s, 0u);
    /* Follow-through: arcs sample the charge surge 100 ms late. */
    int arc_energy = np_energy(s, 100u);
    int gx = np_glitch(s, 3u);
    int gy = np_glitch(s, 17u);
    uint32_t cycle_phase = s->now_ms % NP_CYCLE_MS;
    bool flash = cycle_phase < NP_FLASH_MS;
    /* Anticipation: one frame before the cycle, nodes pull in and the seam
     * dims — a counter-move before the discharge. */
    bool antic = cycle_phase >= NP_CYCLE_MS - 100u;
    int contract = antic ? 1 : 0;
    uint32_t tick = s->now_ms / 75u;
    np_point_t nodes[NP_NODE_COUNT];
    bool arc_flash[NP_NODE_COUNT];

    kso_draw_text_centered(c, 32, 2, "NECRON", true);
    kso_draw_text_centered(c, 32, 11, "PYLON", true);
    kso_hline(c, 2, 20, 60, true);
    np_dust(c, s->now_ms, 77u, 23, 108);

    for (int i = 0; i < NP_NODE_COUNT; i++) {
        uint32_t start = (uint32_t)i * 100u;
        np_node_position(s, i, gx, gy, contract, &nodes[i]);
        /* Stagger: the discharge travels around the triangle, one arc per
         * 100 ms frame (300 ms cap). */
        arc_flash[i] = cycle_phase >= start && cycle_phase < start + 300u;
    }
    np_arc(c, nodes[0], nodes[1], arc_energy, tick, 11u, gx, arc_flash[0]);
    np_arc(c, nodes[1], nodes[2], arc_energy, tick, 29u, gx, arc_flash[1]);
    np_arc(c, nodes[2], nodes[0], arc_energy, tick, 47u, gx, arc_flash[2]);

    np_obelisk(c, 32 + gx, 26 + gy, energy, s->now_ms, flash, antic);
    if (cycle_phase < NP_FLASH_MS + 100u) {
        np_discharge(c, 32 + gx, 60 + gy, cycle_phase, energy);
    }
    for (int i = 0; i < NP_NODE_COUNT; i++) {
        np_draw_node(c, nodes[i], s->now_ms, i, energy);
    }

    kso_hline(c, 2, 114, 60, true);
    np_draw_wpm(c, 32, 118, s->wpm);
}

/* Two-segment thin limb with small mechanical joint caps. */
static void np_limb(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                    int x2, int y2) {
    kso_line(c, x0, y0, x1, y1, true);
    kso_line(c, x1, y1, x2, y2, true);
    kso_fill_circle(c, x1, y1, 1, true);
    kso_fill_circle(c, x2, y2, 1, true);
}

/* Dither halo around the staff tip; typing and discharge widen the halo. */
static void np_staff_glow(kso_canvas_t *c, int cx, int cy, int energy,
                          uint32_t now_ms, bool flash) {
    int pulse = (kso_sin32(now_ms / 90u) + 127) / 254;
    int radius = 4 + energy / 2 + pulse;
    if (flash) radius += 4;
    uint32_t tick = now_ms / 70u;

    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > radius * radius) continue;
            uint32_t h = np_hash((uint32_t)(dx + 20) * 13u +
                                 (uint32_t)(dy + 20) * 29u + tick);
            uint32_t density = (uint32_t)(48 + energy * 20 + (flash ? 70 : 0));
            if (d2 <= 4 || (h >> 24) < density) kso_px(c, cx + dx, cy + dy, true);
        }
    }
    kso_fill_circle(c, cx, cy, energy >= 6 ? 2 : 1, true);
    for (uint32_t i = 0u; i < 4u; i++) {
        uint32_t phase = i * 8u + now_ms / 180u;
        int dx = kso_sin32(phase + 8u);
        int dy = kso_sin32(phase);
        int length = radius + 2;
        kso_line(c, cx + dx * 2 / 127, cy + dy * 2 / 127,
                 cx + dx * length / 127, cy + dy * length / 127, true);
    }
}

/* Original geometric warrior: mask body, wire-thin limbs, and a rod staff. */
static void np_warrior(kso_canvas_t *c, const kso_state_t *s, int energy,
                       int gx, int gy, bool flash) {
    int cx = 28 + gx;
    int top = 29 + gy;
    int staff_x = 51 + gx;
    int tip_y = 25 + gy;

    np_staff_glow(c, staff_x, tip_y, energy, s->now_ms, flash);
    kso_line(c, staff_x, tip_y + 3, staff_x - 4, 105, true);
    kso_line(c, staff_x + 1, tip_y + 4, staff_x - 3, 105, true);

    /* Far limbs first, then the masked torso and near limbs. */
    np_limb(c, cx - 3, top + 23, cx - 9, top + 43, cx - 13, top + 73);
    np_limb(c, cx + 3, top + 23, cx + 8, top + 42, cx + 12, top + 73);
    kso_hline(c, cx - 16, top + 77, 8, true);
    kso_hline(c, cx + 9, top + 77, 8, true);

    np_limb(c, cx - 8, top + 13, cx - 15, top + 27, cx - 10, top + 39);
    np_limb(c, cx + 8, top + 13, cx + 14, top + 25, staff_x - 1, top + 23);

    kso_fill_rect(c, cx - 11, top + 11, 6, 5, true);
    kso_fill_rect(c, cx + 6, top + 11, 6, 5, true);
    kso_line(c, cx - 11, top + 11, cx - 8, top + 8, true);
    kso_line(c, cx + 11, top + 11, cx + 8, top + 8, true);
    kso_blit_mask(c, cx - NP_WARRIOR_W / 2, top,
                  NP_WARRIOR_W, NP_WARRIOR_H, NP_WARRIOR_MASK, true);

    /* Crest, visor, and reactor slit are animated separately from the mask. */
    kso_line(c, cx, top - 5, cx, top - 1, true);
    kso_px(c, cx - 1, top - 5, true);
    kso_px(c, cx + 1, top - 5, true);
    kso_fill_rect(c, cx - 3, top + 5, 7, 2, false);
    int eye = kso_sin32(s->now_ms / 110u) > -20 ? 2 : 1;
    kso_fill_rect(c, cx - eye / 2, top + 5, eye, 2, true);
    kso_vline(c, cx, top + 12, 9, false);
    for (int y = top + 12; y < top + 21; y++) {
        uint32_t h = np_hash((uint32_t)y * 19u + s->now_ms / 85u);
        if (flash || energy >= 5 || (h >> 24) < (uint32_t)(45 + energy * 20)) {
            kso_px(c, cx, y, true);
        }
    }

    /* Angular hip plates preserve the warrior silhouette without bulk. */
    kso_line(c, cx - 5, top + 22, cx - 8, top + 31, true);
    kso_line(c, cx + 5, top + 22, cx + 8, top + 31, true);
    kso_hline(c, 2, 109, 60, true);
}

static void np_phase_gauge(kso_canvas_t *c, int energy) {
    if (energy < 0) energy = 0;
    if (energy > NP_ENERGY_MAX) energy = NP_ENERGY_MAX;
    kso_draw_text_centered(c, 32, 112, "PHASE", true);
    kso_rect(c, 3, 121, 58, 6, true);
    for (int i = 0; i < NP_ENERGY_MAX; i++) {
        if (i < energy) kso_fill_rect(c, 5 + i * 7, 122, 5, 4, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int energy = np_energy(s, 0u);
    int gx = np_glitch(s, 7u);
    int gy = np_glitch(s, 23u);
    bool flash = (s->now_ms % NP_CYCLE_MS) < NP_FLASH_MS;

    kso_draw_text_centered(c, 32, 2, "WARRIOR", true);
    kso_draw_text_centered(c, 32, 11, "PHASE LINK", true);
    kso_hline(c, 2, 20, 60, true);
    np_dust(c, s->now_ms, 131u, 23, 106);
    np_warrior(c, s, energy, gx, gy, flash);
    np_phase_gauge(c, energy);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
