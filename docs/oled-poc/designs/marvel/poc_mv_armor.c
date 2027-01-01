// Animation: balanced
/*
 * PoC 54 — "Armor Power-Up" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every frame is derived from now_ms and the state snapshot; there is no
 * persistent mutable state. A 5.2 s diagnostic cycle progressively traces the
 * original angular armor outlines. Typing energy drives the reactor dither and
 * modifiers illuminate the eye slits.
 *
 * Left:  geometric helmet and chest plate, counter-rotating reactor rings,
 *        and a checkerboard repulsor palm whose glow densifies with WPM.
 * Right: gauntlet close-up with a spinning palm emitter, recent-typing charge
 *        bar, modifier pips, and scrolling SYSTEMS ONLINE status.
 *
 * Motion: decelerate (ease-out) family on the power-trace segments and the
 *         crest fade-in. Hero = the tracing armor outline and reactor core;
 *         support = eye-slit under-glow, staggered gauntlet fingers, charge
 *         bar; texture = counter-rotating dither rings and palm halo.
 *         Anticipation: reactor rings contract 1 px during the final 100 ms
 *         of the 5200 ms cycle before the re-trace. Follow-through: the
 *         chevron crest Bayer-fades in over 200 ms after the helmet outline
 *         lands, and the four fingers stagger in 100 ms apart (cap 500 ms).
 *         All durations are multiples of 100 ms; fades use 4x4 Bayer dither.
 */
#include "oled_canvas.h"

#define ARMOR_CYCLE_MS 5200u
#define ARMOR_DRAW_MS  1800u
#define ARMOR_ANTIC_MS  100u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Ease-out: quarter-sine decelerate, t in [0,256] -> [0,256].
 * Bayer 4x4 ordered dither simulates opacity on the 1-bit panel.
 * ------------------------------------------------------------------------ */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Mask blit whose pixels thin out with a Bayer fade at level 0..16. */
static void blit_mask_dithered(kso_canvas_t *c, int x, int y, int w, int h,
                               const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if ((rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) != 0u) {
                dither_px(c, x + i, y + j, level);
            }
        }
    }
}

/* Trace each segment in order, including a partial segment while power rises. */
static void draw_progress_path(kso_canvas_t *c, const int8_t (*segments)[4],
                               unsigned count, uint32_t phase) {
    if (count == 0u) return;
    for (unsigned i = 0; i < count; i++) {
        uint32_t start = (uint32_t)i * ARMOR_DRAW_MS / (uint32_t)count;
        uint32_t end = (uint32_t)(i + 1u) * ARMOR_DRAW_MS / (uint32_t)count;
        int x0 = segments[i][0];
        int y0 = segments[i][1];
        int x1 = segments[i][2];
        int y1 = segments[i][3];
        if (phase >= end) {
            kso_line(c, x0, y0, x1, y1, true);
        } else if (phase > start) {
            uint32_t span = end - start;
            /* Ease-out per segment: the trace lands and settles, not linear. */
            int t = ease_out((int)((phase - start) * 256u / span)) / 2;
            int x = x0 + (x1 - x0) * t / 128;
            int y = y0 + (y1 - y0) * t / 128;
            kso_line(c, x0, y0, x, y, true);
        }
    }
}

/* Original open-face angular helmet; the last segments are interior braces. */
static const int8_t HELMET_PATH[][4] = {
    {32, 14, 43, 17}, {43, 17, 50, 25}, {50, 25, 52, 39},
    {52, 39, 46, 51}, {46, 51, 38, 56}, {38, 56, 26, 56},
    {26, 56, 18, 51}, {18, 51, 12, 39}, {12, 39, 14, 25},
    {14, 25, 21, 17}, {21, 17, 32, 14}, {32, 14, 32, 25},
    {21, 17, 26, 27}, {43, 17, 38, 27}, {18, 51, 25, 45},
    {46, 51, 39, 45},
};

/* Broad chest silhouette around the circular reactor. */
static const int8_t CHEST_PATH[][4] = {
    {20, 58, 44, 58}, {44, 58, 54, 66}, {54, 66, 50, 91},
    {50, 91, 40, 99}, {40, 99, 24, 99}, {24, 99, 14, 91},
    {14, 91, 10, 66}, {10, 66, 20, 58}, {20, 58, 25, 65},
    {44, 58, 39, 65}, {14, 91, 23, 86}, {50, 91, 41, 86},
};

/* Gauntlet palm and wrist, followed by two interior tendon braces. */
static const int8_t GAUNTLET_PATH[][4] = {
    {18, 43, 46, 43}, {46, 43, 54, 53}, {54, 53, 50, 78},
    {50, 78, 42, 88}, {42, 88, 42, 96}, {42, 96, 22, 96},
    {22, 96, 22, 88}, {22, 88, 14, 78}, {14, 78, 10, 53},
    {10, 53, 18, 43}, {18, 43, 24, 52}, {46, 43, 40, 52},
    {22, 88, 42, 88},
};

/* Eleven-by-five original chevron crest, row-major MSB-first 1bpp. */
static const uint8_t ARMOR_CREST[10] = {
    0x80, 0x20,   /* #.........# */
    0xC0, 0x60,   /* ##.......## */
    0x71, 0xC0,   /* .###...###. */
    0x3F, 0x80,   /* ..#######.. */
    0x1F, 0x00,   /* ...#####... */
};

static const uint8_t MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};

static uint32_t power_phase(uint32_t now_ms) {
    return now_ms % ARMOR_CYCLE_MS;
}

/* Typing energy 0..8: sustained WPM plus a wrap-safe recent-press boost. */
static int armor_energy(const kso_state_t *s) {
    int energy = (int)(s->wpm / 14u);
    uint32_t age = s->now_ms - s->last_press_ms;
    if (energy > 6) energy = 6;
    if (s->last_press_ms != 0u && age < 1600u) energy += 2;
    else if (s->last_press_ms != 0u && age < 3200u) energy += 1;
    if (energy > 8) energy = 8;
    return energy;
}

/* Charge 0..48: WPM baseline plus a press boost that decays over 2.4 s. */
static int repulsor_charge(const kso_state_t *s) {
    int charge = (int)((uint32_t)s->wpm * 40u / 120u);
    uint32_t age = s->now_ms - s->last_press_ms;
    if (charge > 32) charge = 32;
    if (s->last_press_ms != 0u && age < 2400u) {
        charge += (int)((2400u - age) * 20u / 2400u);
    }
    if (charge > 48) charge = 48;
    return charge;
}

/* Thirty-two sine-placed samples make a rotating, hashed dither ring. */
static void dither_ring(kso_canvas_t *c, int cx, int cy, int radius,
                        uint32_t phase, int density, uint32_t salt) {
    if (density < 1) density = 1;
    if (density > 16) density = 16;
    for (unsigned i = 0; i < 32u; i++) {
        uint32_t h = ((uint32_t)i * 2654435761u + salt * 97u) >> 24;
        uint32_t a;
        int x;
        int y;
        if ((int)(h & 15u) >= density) continue;
        a = phase + (uint32_t)i;
        x = cx + kso_sin32(a) * radius / 127;
        y = cy + kso_sin32(a + 8u) * radius / 127;
        kso_px(c, x, y, true);
        if ((h & 16u) != 0u) kso_px(c, x + 1, y, true);
        if ((h & 32u) != 0u) kso_px(c, x, y + 1, true);
    }
}

/* Mirrored five-row eye slits: sparse when safe, solid when any mod is held. */
static void eye_slit(kso_canvas_t *c, int y, bool mirror, bool lit) {
    static const int8_t SPANS[5][2] = {
        {-3, 3}, {-5, 5}, {-5, 4}, {-4, 3}, {-3, 2}
    };
    for (unsigned row = 0; row < 5u; row++) {
        int x0 = 22 + SPANS[row][0];
        int x1 = 22 + SPANS[row][1];
        if (mirror) {
            int swap = 63 - x0;
            x0 = 63 - x1;
            x1 = swap;
        }
        if (lit) {
            kso_hline(c, x0, y + (int)row, x1 - x0 + 1, true);
        } else {
            for (int x = x0; x <= x1; x++) {
                if ((x & 3) == 0) kso_px(c, x, y + (int)row, true);
            }
        }
    }
}

/* Always-three-digit byte readout keeps the telemetry layout fixed. */
static void draw_byte(kso_canvas_t *c, int x, int y, uint8_t value) {
    char text[4];
    text[0] = (char)('0' + (value / 100u) % 10u);
    text[1] = (char)('0' + (value / 10u) % 10u);
    text[2] = (char)('0' + value % 10u);
    text[3] = '\0';
    kso_draw_text(c, x, y, text, true);
}

/* A small open palm with a WPM-controlled checkerboard emitter halo. */
static void repulsor_palm(kso_canvas_t *c, int cx, int cy,
                          uint8_t wpm, uint32_t now_ms) {
    int density = 1 + (int)(wpm / 16u);
    int radius = 8 + kso_sin32(now_ms / 200u) * 2 / 127;
    uint32_t tick = now_ms / 100u;
    if (density > 8) density = 8;
    for (int dy = -10; dy <= 10; dy++) {
        for (int dx = -10; dx <= 10; dx++) {
            int d2 = dx * dx + dy * dy;
            int x = cx + dx;
            int y = cy + dy;
            uint32_t h;
            if (d2 > radius * radius || d2 < 16) continue;
            if (((x + y) & 1) != 0) continue;
            h = ((uint32_t)x * 2654435761u + (uint32_t)y * 2246822519u +
                 tick * 97u) >> 24;
            if ((int)(h & 7u) < density) kso_px(c, x, y, true);
        }
    }

    /* Four finger plates, thumb, and palm are original geometric shapes. */
    kso_round_rect(c, 35, 102, 4, 10, 1, true);
    kso_round_rect(c, 40, 99, 4, 13, 1, true);
    kso_round_rect(c, 45, 100, 4, 12, 1, true);
    kso_round_rect(c, 50, 104, 4, 9, 1, true);
    kso_line(c, 38, 111, 32, 115, true);
    kso_line(c, 32, 115, 35, 119, true);
    kso_round_rect(c, 38, 108, 13, 16, 4, true);
    kso_fill_circle(c, cx, cy, 4, true);
    kso_fill_circle(c, cx, cy, 2, false);
    kso_px(c, cx, cy, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = power_phase(s->now_ms);
    uint32_t chest_phase = phase > 200u ? phase - 200u : 0u;
    /* Anticipation: 100 ms counter-move — the reactor rings contract 1 px
     * before the cycle re-traces, telegraphing the next power-up. */
    int antic = phase >= ARMOR_CYCLE_MS - ARMOR_ANTIC_MS ? 1 : 0;
    int energy = armor_energy(s);

    kso_draw_text(c, 2, 2, "ARMOR", true);
    kso_draw_text(c, 46, 2, "01", true);
    kso_hline(c, 2, 11, 60, true);

    draw_progress_path(c, HELMET_PATH,
                       (unsigned)(sizeof(HELMET_PATH) / sizeof(HELMET_PATH[0])),
                       phase);
    /* Follow-through: the crest Bayer-fades in over 200 ms once the helmet
     * outline completes, settling one beat after the hero trace lands. */
    if (phase >= ARMOR_DRAW_MS) {
        uint32_t fade = phase - ARMOR_DRAW_MS;
        int level = fade >= 200u ? 16 : (int)(fade * 15u / 200u) + 1;
        blit_mask_dithered(c, 27, 20, 11, 5, ARMOR_CREST, level);
    }
    eye_slit(c, 31, false, s->mods != 0u);
    eye_slit(c, 31, true, s->mods != 0u);
    if (s->mods != 0u) {
        /* Support layer: dithered under-glow densifies with typing energy. */
        for (int x = 17; x <= 46; x++) {
            dither_px(c, x, 37, 2 + energy);
        }
    }

    draw_progress_path(c, CHEST_PATH,
                       (unsigned)(sizeof(CHEST_PATH) / sizeof(CHEST_PATH[0])),
                       chest_phase);
    dither_ring(c, 32, 78, 14 - antic, s->now_ms / 100u, 4 + energy, 1u);
    dither_ring(c, 32, 78, 10 - antic, 0u - s->now_ms / 100u, 3 + energy, 2u);
    kso_fill_circle(c, 32, 78, 5, true);
    kso_fill_circle(c, 32, 78, 3, false);
    kso_fill_circle(c, 32, 78, energy >= 6 ? 2 : 1, true);

    for (int i = 0; i < 8; i++) {
        if (i < energy) kso_fill_rect(c, 2 + i * 3, 102, 2, 2, true);
        else kso_px(c, 2 + i * 3, 102, true);
    }
    kso_draw_text(c, 2, 109, "WPM", true);
    draw_byte(c, 2, 118, s->wpm);
    repulsor_palm(c, 44, 114, s->wpm, s->now_ms);
}

/* Four segmented finger plates appear in sequence during the power trace. */
static void gauntlet_fingers(kso_canvas_t *c, uint32_t phase) {
    static const int8_t FINGERS[4][4] = {
        {6, 26, 11, 24}, {18, 19, 11, 31},
        {30, 16, 11, 34}, {42, 21, 11, 29}
    };
    for (unsigned i = 0; i < 4u; i++) {
        int x = FINGERS[i][0];
        int y = FINGERS[i][1];
        int w = FINGERS[i][2];
        int h = FINGERS[i][3];
        if (phase < 200u + (uint32_t)i * 100u) continue;
        kso_round_rect(c, x, y, w, h, 3, true);
        kso_hline(c, x + 2, y + h / 2, w - 4, true);
        kso_vline(c, x + w / 2, y + 3, 4, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = power_phase(s->now_ms);
    int charge = repulsor_charge(s);
    int antic = phase >= ARMOR_CYCLE_MS - ARMOR_ANTIC_MS ? 1 : 0;

    kso_draw_text_centered(c, 32, 2, "GAUNTLET", true);
    for (unsigned i = 0; i < 4u; i++) {
        int x = 19 + (int)i * 7;
        kso_rect(c, x, 11, 5, 3, true);
        if ((s->mods & MOD_BITS[i]) != 0u) {
            kso_fill_rect(c, x + 1, 12, 3, 1, true);
        }
    }

    gauntlet_fingers(c, phase);
    draw_progress_path(c, GAUNTLET_PATH,
                       (unsigned)(sizeof(GAUNTLET_PATH) / sizeof(GAUNTLET_PATH[0])),
                       phase);
    dither_ring(c, 32, 64, 15 - antic, 0u - s->now_ms / 100u, 2 + charge / 6, 5u);
    dither_ring(c, 32, 64, 11 - antic, s->now_ms / 100u, 2 + charge / 8, 7u);
    kso_fill_circle(c, 32, 64, 6, true);
    kso_fill_circle(c, 32, 64, 4, false);
    kso_fill_circle(c, 32, 64, charge >= 36 ? 2 : 1, true);

    kso_draw_text(c, 4, 98, "CHARGE", true);
    draw_byte(c, 45, 98, (uint8_t)(charge * 100 / 48));
    kso_rect(c, 4, 107, 56, 6, true);
    if (charge > 0) {
        kso_fill_rect(c, 6, 108, charge * 52 / 48, 4, true);
    }
    for (int x = 12; x < 58; x += 6) kso_vline(c, x, 108, 4, false);

    if (s->mods != 0u) {
        kso_draw_marquee_centered(c, 0, 64, 119, "SYSTEMS ONLINE",
                                  s->now_ms, true);
    } else {
        kso_draw_text_centered(c, 32, 119, "STANDBY", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
