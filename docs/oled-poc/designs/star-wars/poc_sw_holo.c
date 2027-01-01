// Animation: balanced
/*
 * PoC 54 — "Holo Message" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: an original, geometric homage to a holographic distress
 * transmission. Everything is derived from the state snapshot and now_ms;
 * there is no persistent state, heap, floating point, or device access.
 * Hashes re-roll the scanline dropouts every 90 ms, while sine phases provide
 * gentle projector drift. A press within the last 200 ms boosts the right
 * half's projection and eye lens.
 *
 * Left:  a small trapezoid projector emits a widening cone. Inside it, an
 *        original hooded-messenger mask is drawn one scanline at a time;
 *        rows randomly disappear or tear sideways, with periodic full
 *        dropouts. A scrolling SIGNAL LOST distress marquee sits at the base.
 * Right: an original dome-on-body projector droid with a glowing eye lens,
 *        a rotating hologram ring and beam, WPM signal-strength bars, and a
 *        scrolling TRANSMISSION label. Keypresses make the hologram surge.
 *
 * Motion: hero = hologram surge on press — anticipation = ring contracts 1px
 * for 100ms before expanding; follow-through = outer surge ring lingers
 * 100ms after the core settles, Bayer-dithered. Support = projector cone
 * scanlines (hash dropout, continuous). Texture = droid eye lens pulse
 * (slow sine). Figure scanline fade uses Bayer dither density rather than
 * binary row drop for smoother hologram decay. All durations 100ms-quantized.
 */
#include "oled_canvas.h"

#define FIGURE_W 24
#define FIGURE_H 52
#define DROID_W 32
#define DROID_H 42
#define SURGE_MS 200u
#define SURGE_ANTIC_MS 100u
#define SURGE_FOLLOW_MS 100u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Original 24x52 hooded messenger, row-major MSB-first 1bpp.
 * The raised arm and folded robe are geometric shapes, not a copied sprite. */
static const uint8_t FIGURE_MASK[FIGURE_H][3] = {
    {0x00, 0x3C, 0x00}, /* ..........####.......... */
    {0x00, 0xFF, 0x00}, /* ........########........ */
    {0x03, 0xFF, 0xC0}, /* ......############...... */
    {0x07, 0xFF, 0xE0}, /* .....##############..... */
    {0x0F, 0xFF, 0xF0}, /* ....################.... */
    {0x0F, 0x81, 0xF0}, /* ....#####......#####.... */
    {0x0F, 0x81, 0xF0}, /* ....#####......#####.... */
    {0x0F, 0x81, 0xF0}, /* ....#####......#####.... */
    {0x07, 0x81, 0xE0}, /* .....####......####..... */
    {0x07, 0x81, 0xE0}, /* .....####......####..... */
    {0x03, 0x81, 0xC7}, /* ......###......###...### */
    {0x03, 0x81, 0xC7}, /* ......###......###...### */
    {0x01, 0xFF, 0x87}, /* .......##########....### */
    {0x01, 0xFF, 0x87}, /* .......##########....### */
    {0x03, 0xC3, 0xFF}, /* ......####....########## */
    {0x07, 0xC3, 0xFE}, /* .....#####....#########. */
    {0x0F, 0xFF, 0xFE}, /* ....###################. */
    {0x7F, 0xFF, 0xFC}, /* .#####################.. */
    {0x7F, 0xFF, 0xFC}, /* .#####################.. */
    {0x7F, 0xFF, 0xFE}, /* .######################. */
    {0x7F, 0xFF, 0xF8}, /* .####################... */
    {0x3E, 0xEF, 0x78}, /* ..#####.###.####.####... */
    {0x3E, 0xEF, 0x60}, /* ..#####.###.####.##..... */
    {0x3E, 0xEF, 0x60}, /* ..#####.###.####.##..... */
    {0x3E, 0xEF, 0x60}, /* ..#####.###.####.##..... */
    {0x1F, 0xFF, 0xE0}, /* ...################..... */
    {0x1E, 0xEF, 0x70}, /* ...####.###.####.###.... */
    {0x1E, 0xEF, 0x70}, /* ...####.###.####.###.... */
    {0x0E, 0xEF, 0x70}, /* ....###.###.####.###.... */
    {0x0E, 0xEF, 0x70}, /* ....###.###.####.###.... */
    {0x0F, 0xFF, 0xF0}, /* ....################.... */
    {0x0E, 0xEF, 0x70}, /* ....###.###.####.###.... */
    {0x1E, 0xEF, 0x78}, /* ...####.###.####.####... */
    {0x1E, 0xEF, 0x78}, /* ...####.###.####.####... */
    {0x1E, 0xEF, 0x78}, /* ...####.###.####.####... */
    {0x1F, 0xFF, 0xF8}, /* ...##################... */
    {0x1E, 0xEF, 0x78}, /* ...####.###.####.####... */
    {0x1E, 0xEF, 0x78}, /* ...####.###.####.####... */
    {0x3E, 0xEF, 0x7C}, /* ..#####.###.####.#####.. */
    {0x3E, 0xEF, 0x7C}, /* ..#####.###.####.#####.. */
    {0x3F, 0xFF, 0xFC}, /* ..####################.. */
    {0x3E, 0xEF, 0x7C}, /* ..#####.###.####.#####.. */
    {0x3E, 0xEF, 0x7C}, /* ..#####.###.####.#####.. */
    {0x3E, 0xEF, 0x7C}, /* ..#####.###.####.#####.. */
    {0x7E, 0xEF, 0x7E}, /* .######.###.####.######. */
    {0x7F, 0xFF, 0xFE}, /* .######################. */
    {0x7E, 0xEF, 0x7E}, /* .######.###.####.######. */
    {0x7E, 0xEF, 0x7E}, /* .######.###.####.######. */
    {0x76, 0x67, 0x76}, /* .###.##..##..###.###.##. */
    {0x6E, 0xEE, 0x6E}, /* .##.###.###.###..##.###. */
    {0x5D, 0xDD, 0xDC}, /* .#.###.###.###.###.###.. */
    {0x3A, 0xAB, 0x3A}  /* ..###.#.#.#.#.##..###.#. */
};

/* Original 32x42 dome-on-body projector droid silhouette. The large eye
 * socket, side sensors, panel opening, and three feet are cut into the mask. */
static const uint8_t DROID_MASK[DROID_H][4] = {
    {0x00, 0x03, 0xC0, 0x00}, /* ..............####.............. */
    {0x00, 0x1F, 0xF8, 0x00}, /* ...........##########........... */
    {0x00, 0x7F, 0xFE, 0x00}, /* .........##############......... */
    {0x01, 0xFF, 0xFF, 0x80}, /* .......##################....... */
    {0x03, 0xFF, 0xFF, 0xC0}, /* ......####################...... */
    {0x07, 0xF0, 0x0F, 0xE0}, /* .....#######........#######..... */
    {0x0F, 0xF0, 0x0F, 0xF0}, /* ....########........########.... */
    {0x1E, 0x30, 0x0C, 0x78}, /* ...####...##........##...####... */
    {0x3E, 0x30, 0x0C, 0x7C}, /* ..#####...##........##...#####.. */
    {0x3E, 0x30, 0x0C, 0x7C}, /* ..#####...##........##...#####.. */
    {0x3E, 0x30, 0x0C, 0x7C}, /* ..#####...##........##...#####.. */
    {0x3F, 0xF0, 0x0F, 0xFC}, /* ..##########........##########.. */
    {0x3F, 0xFF, 0xFF, 0xFC}, /* ..############################.. */
    {0x3F, 0xFF, 0xFF, 0xFC}, /* ..############################.. */
    {0x03, 0xFF, 0xFF, 0xC0}, /* ......####################...... */
    {0x07, 0xFF, 0xFF, 0xE0}, /* .....######################..... */
    {0x0F, 0xFF, 0xFF, 0xF0}, /* ....########################.... */
    {0x0F, 0xFF, 0xFF, 0xF0}, /* ....########################.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xE0, 0x07, 0xF0}, /* ....#######..........#######.... */
    {0x0F, 0xFF, 0xFF, 0xF0}, /* ....########################.... */
    {0x0F, 0x9F, 0xF9, 0xF0}, /* ....#####..##########..#####.... */
    {0x0F, 0x9F, 0xF9, 0xF0}, /* ....#####..##########..#####.... */
    {0x0F, 0x9F, 0xF9, 0xF0}, /* ....#####..##########..#####.... */
    {0x0F, 0x9F, 0xF9, 0xF0}, /* ....#####..##########..#####.... */
    {0x07, 0xFF, 0xFF, 0xE0}, /* .....######################..... */
    {0x03, 0xFF, 0xFF, 0xC0}, /* ......####################...... */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x3F, 0x7F, 0xFE, 0xFC}, /* ..######.##############.######.. */
    {0x7F, 0xF0, 0x0F, 0xFE}  /* .###########........###########. */
};

/* Avalanche-style integer hash; no random state is retained between frames. */
static uint32_t holo_hash(uint32_t a, uint32_t b) {
    uint32_t h = a * 2654435761u + b * 2246822519u + 97u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return h;
}

/* A short, deterministic full-frame dropout every 19 hash buckets. */
static bool holo_dropout(uint32_t now_ms) {
    return ((now_ms / 90u) % 19u) == 6u;
}

static bool press_surge(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return false;
    return (s->now_ms - s->last_press_ms) < SURGE_MS;
}

/* Cone walls are fixed geometry; only the interior scanlines are hashed. */
static void draw_cone(kso_canvas_t *c, uint32_t now_ms, bool dropout) {
    kso_line(c, 26, 98, 6, 20, true);
    kso_line(c, 38, 98, 58, 20, true);
    kso_hline(c, 6, 20, 53, true);
    kso_hline(c, 26, 98, 13, true);
    if (dropout) return;

    /* Sparse horizontal slices make the volume readable without filling it. */
    uint32_t tick = now_ms / 90u;
    for (int y = 28; y < 96; y += 8) {
        int half = 6 + (98 - y) * 20 / 78;
        int left = 32 - half + 2;
        int right = 32 + half - 2;
        for (int x = left; x <= right; x += 4) {
            if ((holo_hash((uint32_t)x, tick + (uint32_t)y) & 3u) != 0u) {
                kso_px(c, x, y, true);
            }
        }
    }
}

/* Draw just the rows that pass hash(row, now_ms/90), optionally tearing them.
 * Motion: scanline dropout uses Bayer-dithered density per row (smoother
 * hologram decay) rather than binary row on/off. */
static void draw_figure(kso_canvas_t *c, uint32_t now_ms, bool dropout) {
    if (dropout) return;
    uint32_t tick = now_ms / 90u;
    int sway = kso_sin32(now_ms / 240u) * 2 / 127;
    int bob = kso_sin32(now_ms / 360u + 8u) * 2 / 127;

    for (int row = 0; row < FIGURE_H; row += 2) {
        uint32_t h = holo_hash((uint32_t)row, tick);
        /* Bayer density: rows fade via dither threshold, not binary skip. */
        int opacity = 16 - (int)((h & 7u) * 2u);  /* 2..16 density per row */
        int tear = 0;
        if (((h >> 8) & 7u) == 0u) {
            tear = (int)((h >> 16) & 3u) - 2; /* -2..1 pixel horizontal tear */
        }
        int bx = 20 + sway + tear;
        int by = 25 + bob + row;
        for (int col = 0; col < FIGURE_W; col++) {
            if ((FIGURE_MASK[row][col >> 3] & (uint8_t)(0x80u >> (col & 7))) == 0u)
                continue;
            if (dither_px(bx + col, by, opacity)) kso_px(c, bx + col, by, true);
        }
    }
}

static void draw_projector_base(kso_canvas_t *c, uint32_t now_ms) {
    /* Filled trapezoid: narrow at the emitter, wider at the desk. */
    for (int y = 98; y <= 106; y++) {
        int half = 6 + (y - 98) / 2;
        kso_hline(c, 32 - half, y, 2 * half + 1, true);
    }
    kso_fill_rect(c, 29, 100, 7, 3, false);
    if (kso_sin32(now_ms / 130u) > -32) {
        kso_hline(c, 30, 101, 5, true);
    }
    kso_px(c, 25, 108, true);
    kso_px(c, 39, 108, true);
}

/* A dotted/solid ring plotted with the SDK's integer sine, not trig floats. */
static void holo_ring(kso_canvas_t *c, int cx, int cy, int radius,
                      uint32_t phase, bool solid) {
    int step = solid ? 1 : 2;
    for (int a = 0; a < 32; a += step) {
        int x = cx + kso_sin32((uint32_t)a + phase) * radius / 127;
        int y = cy - kso_sin32((uint32_t)a + phase + 8u) * radius / 127;
        kso_px(c, x, y, true);
    }
}

static void draw_droid_hologram(kso_canvas_t *c, const kso_state_t *s,
                                bool surge, bool dropout) {
    if (dropout && !surge) return;
    uint32_t phase = s->now_ms / 160u;
    int bob = kso_sin32(s->now_ms / 280u) * 2 / 127;
    int cy = 26 + bob;

    /* Anticipation + follow-through on the surge ring radius.
     * 0-100ms: contract 1px (inhale). 100-300ms: expand with ease-out.
     * 300-400ms: outer ring lingers with Bayer fade (follow-through). */
    uint32_t age = s->last_press_ms != 0u
        ? s->now_ms - s->last_press_ms : UINT32_MAX;
    int radius = 8;
    int outer_opacity = 0;
    if (surge || age < SURGE_MS + SURGE_FOLLOW_MS) {
        if (age < SURGE_ANTIC_MS) {
            radius = 7;  /* anticipation: contract */
        } else if (age < SURGE_MS + SURGE_ANTIC_MS) {
            int p = (int)((age - SURGE_ANTIC_MS) * 256u / SURGE_MS);
            radius = 7 + (ease_out(p) * 5) / 256;  /* expand 7->12 eased */
        } else {
            radius = 8;
            outer_opacity = 16 - (int)((age - SURGE_MS - SURGE_ANTIC_MS)
                                       * 16u / SURGE_FOLLOW_MS);
        }
    }

    holo_ring(c, 32, cy, radius, phase, surge);
    /* Follow-through: outer ring Bayer-fades 100ms after the surge peaks. */
    if (outer_opacity > 0) {
        int orad = radius + 3;
        for (int a = 0; a < 32; a++) {
            int x = 32 + kso_sin32((uint32_t)a + phase + 3u) * orad / 127;
            int y = cy - kso_sin32((uint32_t)a + phase + 3u + 8u) * orad / 127;
            if (dither_px(x, y, outer_opacity)) kso_px(c, x, y, true);
        }
    }

    /* Two widening beam edges connect the projection to the dome. */
    for (int y = cy + radius; y < 44; y += 2) {
        int half = 2 + (43 - y) * 2 / 3;
        kso_px(c, 32 - half, y, true);
        kso_px(c, 32 + half, y, true);
        if (surge) {
            kso_px(c, 32 - half + 1, y, true);
            kso_px(c, 32 + half - 1, y, true);
        }
    }

    /* A tiny original diamond core, enlarged during the press surge. */
    int core = surge ? 3 : 2;
    kso_line(c, 32, cy - core, 32 + core, cy, true);
    kso_line(c, 32 + core, cy, 32, cy + core, true);
    kso_line(c, 32, cy + core, 32 - core, cy, true);
    kso_line(c, 32 - core, cy, 32, cy - core, true);
}

static void draw_droid(kso_canvas_t *c, const kso_state_t *s, bool surge) {
    /* Antenna geometry is separate so the dome mask stays reusable. */
    kso_line(c, 25, 48, 20, 34, true);
    kso_line(c, 39, 48, 44, 37, true);
    kso_px(c, 20, 33, true);
    kso_px(c, 44, 36, true);
    kso_blit_mask(c, 16, 44, DROID_W, DROID_H, &DROID_MASK[0][0], true);

    /* Glowing eye: a dark pupil inside a bright rim, boosted for 200 ms. */
    kso_fill_circle(c, 32, 52, 5, true);
    kso_fill_circle(c, 32, 52, 4, false);
    int lens = surge ? 3 : (kso_sin32(s->now_ms / 110u) > 0 ? 2 : 1);
    kso_fill_circle(c, 32, 52, lens, true);
    if (!surge) kso_px(c, 31, 51, false);
    if (surge) {
        kso_hline(c, 25, 52, 3, true);
        kso_hline(c, 37, 52, 3, true);
        kso_vline(c, 32, 45, 3, true);
    }

    /* Original diamond panel and two alternating body lamps. */
    kso_line(c, 32, 61, 36, 65, true);
    kso_line(c, 36, 65, 32, 69, true);
    kso_line(c, 32, 69, 28, 65, true);
    kso_line(c, 28, 65, 32, 61, true);
    bool lamp = kso_sin32(s->now_ms / 170u + 5u) > 0;
    kso_fill_rect(c, 25, 71, 2, 2, lamp);
    kso_fill_rect(c, 38, 71, 2, 2, !lamp);
}

static void draw_signal_bars(kso_canvas_t *c, const kso_state_t *s) {
    int level = ((int)s->wpm * 6 + 50) / 100;
    if (level > 6) level = 6;
    if (s->wpm != 0u && level == 0) level = 1;

    kso_draw_text_centered(c, 32, 91, "SIGNAL", true);
    for (int i = 0; i < 6; i++) {
        int h = 4 + i * 2;
        int x = 4 + i * 10;
        int y = 113 - h;
        kso_rect(c, x, y, 7, h, true);
        if (i < level) {
            kso_fill_rect(c, x + 1, y + 1, 5, h - 2, true);
            if (((s->now_ms / 140u) + (uint32_t)i) & 1u) {
                kso_px(c, x + 3, y - 1, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    bool dropout = holo_dropout(s->now_ms);
    kso_draw_text_centered(c, 32, 2, "HOLO LINK", true);
    kso_draw_text_centered(c, 32, 11, dropout ? "NO CARRIER" : "INCOMING", true);
    draw_cone(c, s->now_ms, dropout);
    draw_figure(c, s->now_ms, dropout);
    draw_projector_base(c, s->now_ms);
    kso_draw_marquee_centered(c, 1, 62, 118, "SIGNAL LOST", s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bool surge = press_surge(s);
    bool dropout = holo_dropout(s->now_ms);
    kso_draw_marquee_centered(c, 1, 62, 2, "TRANSMISSION", s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, surge ? "BOOST" : "RX-07", true);
    draw_droid_hologram(c, s, surge, dropout);
    draw_droid(c, s, surge);
    draw_signal_bars(c, s);

    char wpm_text[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 2, 119, "WPM", true);
    kso_draw_text(c, 24, 119, wpm_text, true);
    kso_draw_text(c, 46, 119, surge ? "TX" : "RX", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
