// Animation: balanced
/*
 * PoC 224 — "Gothic Cathedral" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and a
 * frozen frame after 60 s. The clock is quantized here as well as by the
 * caller; every pixel is otherwise derived from the state snapshot. Recent
 * typing raises a floor-by-floor window wave, while WPM feeds the rose
 * window's brightness. All artwork is original geometric pixel work.
 *
 * Motion: ease-out on the press surge and the window fade-ins; ease-in-out
 * on the vigil-star twinkle envelope; Bayer dither for all fades. HERO:
 * the typing wave — floors light on a 100 ms-per-floor stagger (500 ms cap)
 * with a 1 px anticipation glint one frame early, each wave-lit window
 * Bayer-fading in over 200 ms; on the right, the rose window surges.
 * SUPPORT: vigil-star twinkle and the staggered window reveals. TEXTURE:
 * starfield and stained-glass dither breathing; the light rays sample the
 * surge 100 ms late so they settle after the hero (follow-through). Beat
 * durations are multiples of 100 ms; the clock was already frame-quantized.
 *
 * Left:  a night exterior with a hash-placed starfield, a central spire and
 *        two flanking towers. Pointed-arch windows open from the lower
 *        floors upward as typing energy rises, with a small vigil star and
 *        a WPM meter below the silhouette.
 * Right: an interior sanctum with a large concentric rose window, radial
 *        tracery, pulsing stained-glass dither, and sine-lit rays fanning
 *        down to a FAITH meter driven by WPM.
 */
#include "oled_canvas.h"

#define CATH_ACTIVE_IDLE_MS 10000u
#define CATH_SLEEP_IDLE_MS  60000u
#define CATH_ROSE_X         32
#define CATH_ROSE_Y         43
#define CATH_ROSE_R         25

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

/* Ease-in-out (symmetric): for repositions and envelopes. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return (256 - ease_out(256 - t * 2)) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Original 7x7 geometric vigil star, row-major and MSB-first. */
static const uint8_t CATH_VIGIL_STAR[7] = {
    0x10u, /* ...#... */
    0x38u, /* ..###.. */
    0x7Cu, /* .#####. */
    0xFEu, /* ####### */
    0x7Cu, /* .#####. */
    0x38u, /* ..###.. */
    0x10u  /* ...#... */
};

/* Full-width deterministic hash for stable placement and glass cells. */
static uint32_t cath_hash(uint32_t n) {
    n = n * 2654435761u + 97u;
    n ^= n >> 13;
    n *= 2246822519u;
    n ^= n >> 16;
    return n;
}

/* A zero timestamp means that there is no recent press to animate. */
static uint32_t cath_press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0xFFFFFFFFu;
    return s->now_ms - s->last_press_ms;
}

static uint32_t cath_idle_time(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return s->now_ms;
    return s->now_ms - s->last_press_ms;
}

/* Quantize animation time to the balanced-mode cadence, then freeze at sleep. */
static uint32_t cath_clock(const kso_state_t *s) {
    uint32_t idle = cath_idle_time(s);
    if (idle >= CATH_SLEEP_IDLE_MS) return CATH_SLEEP_IDLE_MS;
    if (idle >= CATH_ACTIVE_IDLE_MS) return s->now_ms - (s->now_ms % 500u);
    return s->now_ms - (s->now_ms % 100u);
}

/* Shared 0..12 brightness energy: WPM is the baseline, a press adds a surge.
 * The surge decays on an ease-out curve; lag_ms samples it late so support
 * layers (rays) settle one frame after the hero — follow-through. */
static int cath_energy(const kso_state_t *s, uint32_t lag_ms) {
    int energy = (int)(s->wpm / 12u);
    uint32_t age = cath_press_age(s);
    if (age != 0xFFFFFFFFu) age -= lag_ms;
    if (energy > 10) energy = 10;
    if (age < 3000u) {
        energy += ease_out((int)((3000u - age) * 256u / 3000u)) / 128;
    }
    if (energy > 12) energy = 12;
    return energy;
}

/* WPM lights a base set of floors; a recent press raises a travelling wave. */
static int cath_floor_level(const kso_state_t *s, int floor) {
    int level = (int)(s->wpm / 30u);
    uint32_t age = cath_press_age(s);
    if (level > 3) level = 3;
    /* Stagger: the press wave climbs one floor per 100 ms frame, capped at
     * 500 ms total, then holds a +1 glow that fades by 3600 ms. */
    if (age < 500u) {
        int wave = (int)(age / 100u);
        if (floor <= wave) level += 2;
    } else if (age < 3600u) {
        level += 1;
    }
    if (level > 5) level = 5;
    return level;
}

static int cath_abs(int value) {
    return value < 0 ? -value : value;
}

/* Filled upward triangle used for the original spires and roof geometry. */
static void cath_tri_up(kso_canvas_t *c, int cx, int y, int h, int half, bool on) {
    if (h <= 0 || half < 0) return;
    if (h == 1) {
        kso_px(c, cx, y, on);
        return;
    }
    for (int row = 0; row < h; row++) {
        int hw = half * row / (h - 1);
        kso_hline(c, cx - hw, y + row, 2 * hw + 1, on);
    }
}

/* Odd-width pointed arch: one pixel at the tip, then widening to a rectangle. */
static void cath_arch(kso_canvas_t *c, int cx, int top, int w, int h, bool on) {
    if (w <= 0 || h <= 0) return;
    if ((w & 1) == 0) w--;
    if (w <= 0) return;
    int arch = (w + 1) / 2;
    if (arch > h) arch = h;
    for (int row = 0; row < h; row++) {
        int half = w / 2;
        if (arch == 1 && row == 0) half = 0;
        else if (arch > 1 && row < arch) half = (w / 2) * row / (arch - 1);
        kso_hline(c, cx - half, top + row, 2 * half + 1, on);
    }
}

/* Pointed arch filled through the Bayer matrix at the given opacity
 * (16 = solid); used so wave-lit windows can fade in over eased frames. */
static void cath_arch_dither(kso_canvas_t *c, int cx, int top, int w, int h,
                             int opacity) {
    if (w <= 0 || h <= 0) return;
    if ((w & 1) == 0) w--;
    if (w <= 0) return;
    int arch = (w + 1) / 2;
    if (arch > h) arch = h;
    for (int row = 0; row < h; row++) {
        int half = w / 2;
        if (arch == 1 && row == 0) half = 0;
        else if (arch > 1 && row < arch) half = (w / 2) * row / (arch - 1);
        for (int x = cx - half; x <= cx + half; x++) {
            if (bayer_lit(x, top + row, opacity)) kso_px(c, x, top + row, true);
        }
    }
}

/* Cut a dark arch, then optionally fill its inner panes with warm light.
 * opacity < 16 Bayer-fades the panes in (staggered window reveal). */
static void cath_window(kso_canvas_t *c, int cx, int top, int w, int h,
                        bool lit, uint32_t seed, uint32_t t, int opacity) {
    cath_arch(c, cx, top, w, h, false);
    if (lit) {
        cath_arch_dither(c, cx, top + 1, w - 2, h - 2, opacity);
        kso_vline(c, cx, top + 3, h - 4, false);
        kso_hline(c, cx - w / 2 + 1, top + h / 2, w - 2, false);
        int flicker = kso_sin32(t / 180u + (seed & 15u));
        if (flicker > 110) kso_px(c, cx, top + h - 2, false);
    } else if ((cath_hash(seed) & 7u) == 0u) {
        /* A few unlit windows retain a tiny votive glint. */
        kso_px(c, cx, top + h - 2, true);
    }
}

/* True when the window is lit by the WPM baseline alone (no press wave);
 * mirrors cath_window_lit so wave-only windows can be fade-staggered
 * without making baseline-lit windows blink on every press. */
static bool cath_base_lit(const kso_state_t *s, int floor, int column,
                          uint32_t seed) {
    uint32_t h = cath_hash(seed);
    int level = (int)(s->wpm / 30u);
    if (level > 3) level = 3;
    if (level > floor + (int)(h & 1u)) return true;
    return floor == 0 && column == 0 && (seed & 1u) == 0u;
}

static bool cath_window_lit(const kso_state_t *s, int floor, int column,
                            uint32_t seed, uint32_t t) {
    uint32_t h = cath_hash(seed);
    int level = cath_floor_level(s, floor);
    bool lit = level > floor + (int)(h & 1u);
    /* One deterministic lower-floor votive remains during the night. */
    if (floor == 0 && column == 0 && (seed & 1u) == 0u) lit = true;
    if (lit && floor == 3 && kso_sin32(t / 170u + (h & 15u)) > 118) lit = false;
    return lit;
}

/* Integer annulus; squared radii avoid both floats and square roots. */
static void cath_ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    if (r <= 0) return;
    int inner = r - 1;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= inner * inner) kso_px(c, cx + dx, cy + dy, on);
        }
    }
}

/* Eight broad sectors give the glass large, readable stained-glass regions. */
static int cath_sector(int dx, int dy) {
    int ax = cath_abs(dx);
    int ay = cath_abs(dy);
    if (ax > ay * 2) return dx < 0 ? 4 : 0;
    if (ay > ax * 2) return dy < 0 ? 6 : 2;
    if (dx > 0) return dy < 0 ? 1 : 3;
    return dy < 0 ? 5 : 7;
}

static void cath_starfield(kso_canvas_t *c, uint32_t t) {
    for (unsigned i = 0; i < 28u; i++) {
        uint32_t h = cath_hash(i * 2654435761u + 97u);
        int x = (int)(h & 63u);
        int y = 10 + (int)((h >> 8) % 25u);
        int twinkle = kso_sin32(t / 140u + i * 5u);
        if (twinkle > -35) {
            kso_px(c, x, y, true);
            if (i % 7u == 0u && twinkle > 80) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* Solid night silhouette with hollow spires and clean floor courses. */
static void cath_shell(kso_canvas_t *c) {
    cath_tri_up(c, 32, 20, 34, 9, true);
    cath_tri_up(c, 32, 27, 25, 5, false);
    cath_tri_up(c, 12, 41, 24, 7, true);
    cath_tri_up(c, 52, 41, 24, 7, true);
    cath_tri_up(c, 12, 47, 16, 3, false);
    cath_tri_up(c, 52, 47, 16, 3, false);

    kso_fill_rect(c, 24, 51, 17, 65, true);
    kso_fill_rect(c, 6, 63, 13, 53, true);
    kso_fill_rect(c, 45, 63, 13, 53, true);
    kso_fill_rect(c, 18, 86, 28, 30, true);
    cath_tri_up(c, 32, 75, 14, 14, true);

    /* Courses sit between window rows rather than cutting through them. */
    kso_hline(c, 24, 69, 17, false);
    kso_hline(c, 24, 84, 17, false);
    kso_hline(c, 24, 99, 17, false);
    kso_hline(c, 24, 113, 17, false);
    kso_hline(c, 6, 82, 13, false);
    kso_hline(c, 45, 82, 13, false);
    kso_hline(c, 6, 97, 13, false);
    kso_hline(c, 45, 97, 13, false);
    kso_hline(c, 6, 112, 13, false);
    kso_hline(c, 45, 112, 13, false);

    /* Spire ribs and finials are drawn back in after the hollow cuts. */
    kso_vline(c, 32, 22, 29, true);
    kso_vline(c, 12, 43, 20, true);
    kso_vline(c, 52, 43, 20, true);
    kso_line(c, 32, 25, 27, 49, true);
    kso_line(c, 32, 25, 37, 49, true);
    kso_vline(c, 32, 18, 7, true);
    kso_hline(c, 29, 20, 7, true);
    kso_vline(c, 12, 37, 5, true);
    kso_vline(c, 52, 37, 5, true);
}

static void cath_draw_u8(kso_canvas_t *c, int x, int y, uint8_t value) {
    char buf[4];
    int n = 0;
    if (value >= 100u) buf[n++] = (char)('0' + value / 100u);
    if (value >= 10u || n > 0) buf[n++] = (char)('0' + (value / 10u) % 10u);
    buf[n++] = (char)('0' + value % 10u);
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = cath_clock(s);
    cath_starfield(c, t);
    cath_shell(c);

    uint32_t press_age = cath_press_age(s);

    /* Central tower: four floors, two pointed windows per floor. Wave-lit
     * windows Bayer-fade in over 200 ms on a 100 ms-per-floor stagger, and
     * a 1 px tip glint anticipates each floor one frame before it lights. */
    for (int floor = 0; floor < 4; floor++) {
        int top = 100 - floor * 15;
        uint32_t start = (uint32_t)floor * 100u;
        for (int column = 0; column < 2; column++) {
            int cx = column == 0 ? 28 : 36;
            uint32_t seed = (uint32_t)floor * 31u + (uint32_t)column * 7u + 4u;
            bool lit = cath_window_lit(s, floor, column, seed, t);
            int opacity = 16;
            if (lit && !cath_base_lit(s, floor, column, seed) &&
                press_age < start + 200u) {
                opacity = press_age < start ? 0
                    : ease_out((int)((press_age - start) * 256u / 200u)) * 16 / 256;
            }
            if (start > 0u && press_age < start && press_age + 100u >= start) {
                kso_px(c, cx, top, true);  /* anticipation glint */
            }
            cath_window(c, cx, top, 7, 13, lit, seed, t, opacity);
        }
    }
    /* Flanking towers: three floors, with independent deterministic panes. */
    for (int floor = 0; floor < 3; floor++) {
        int top = 98 - floor * 15;
        uint32_t start = (uint32_t)floor * 100u;
        for (int column = 0; column < 2; column++) {
            int cx = column == 0 ? 12 : 52;
            uint32_t seed = 101u + (uint32_t)floor * 37u + (uint32_t)column * 11u;
            bool lit = cath_window_lit(s, floor, column + 2, seed, t);
            int opacity = 16;
            if (lit && !cath_base_lit(s, floor, column + 2, seed) &&
                press_age < start + 200u) {
                opacity = press_age < start ? 0
                    : ease_out((int)((press_age - start) * 256u / 200u)) * 16 / 256;
            }
            if (start > 0u && press_age < start && press_age + 100u >= start) {
                kso_px(c, cx, top, true);  /* anticipation glint */
            }
            cath_window(c, cx, top, 7, 13, lit, seed, t, opacity);
        }
    }

    /* Foreground edges, steps, and the pulsing vigil star. */
    kso_vline(c, 6, 63, 53, true);
    kso_vline(c, 18, 63, 53, true);
    kso_vline(c, 24, 51, 65, true);
    kso_vline(c, 40, 51, 65, true);
    kso_vline(c, 45, 63, 53, true);
    kso_vline(c, 57, 63, 53, true);
    kso_hline(c, 0, 116, 64, true);
    kso_hline(c, 4, 117, 56, true);
    kso_fill_rect(c, 22, 113, 21, 3, true);
    kso_blit_mask(c, 29, 11, 7, 7, CATH_VIGIL_STAR, true);
    /* SUPPORT twinkle: an eased triangle envelope through the Bayer matrix
     * replaces the binary sparkle — the star breathes instead of blinking. */
    for (int i = 0; i < 3; i++) {
        uint32_t vp = (t / 100u + (uint32_t)i * 11u) % 32u;
        int tri = vp < 16u ? (int)vp : 32 - (int)vp;
        int spark_op = ease_in_out(tri * 16) * 16 / 256;
        int sx = i == 0 ? 32 : (i == 1 ? 28 : 36);
        int sy = i == 0 ? 9 : 14;
        if (bayer_lit(sx, sy, spark_op)) kso_px(c, sx, sy, true);
    }

    kso_draw_text_centered(c, 32, 1, "NOCTURNE", true);
    kso_draw_text(c, 2, 120, "WPM", true);
    cath_draw_u8(c, 25, 120, s->wpm);
    kso_rect(c, 46, 120, 16, 7, true);
    int meter = (int)s->wpm;
    if (meter > 100) meter = 100;
    kso_fill_rect(c, 48, 122, 12 * meter / 100, 3, true);
}

/* Stable cell hash plus sine-modulated thresholds makes the glass breathe. */
static void cath_rose_glass(kso_canvas_t *c, uint32_t t, int energy) {
    int pulse = kso_sin32(t / 170u);
    int glow = (pulse + 127) / 8;
    int glint = (kso_sin32(t / 240u + 3u) + 127) / 16;
    for (int dy = -24; dy <= 24; dy++) {
        for (int dx = -24; dx <= 24; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > 24 * 24) continue;
            int band = d2 < 25 ? 0 : (d2 < 100 ? 1 : (d2 < 225 ? 2 : 3));
            int sector = cath_sector(dx, dy);
            int gx = (dx + 24) / 4;
            int gy = (dy + 24) / 4;
            uint32_t h = cath_hash((uint32_t)gx * 73u + (uint32_t)gy * 151u +
                                   (uint32_t)band * 19u + (uint32_t)sector * 31u + 97u);
            int threshold = 8 + band * 3 + (sector % 3) * 2 + energy * 3 + glow / 8;
            bool weave = ((dx + dy + 48 + band) & 1) == 0;
            if ((int)(h & 255u) < threshold && (weave || energy >= 10)) {
                kso_px(c, CATH_ROSE_X + dx, CATH_ROSE_Y + dy, true);
            }
            if (energy > 2 && ((h >> 8) & 15u) == (uint32_t)glint && (h & 7u) == 0u) {
                kso_px(c, CATH_ROSE_X + dx, CATH_ROSE_Y + dy, true);
            }
        }
    }
}

static void cath_rose(kso_canvas_t *c, uint32_t t, int energy) {
    cath_rose_glass(c, t, energy);
    /* Dark gutters separate the bright concentric leading from the glass. */
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 24, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, CATH_ROSE_R, true);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 20, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 18, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 19, true);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 13, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 11, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 12, true);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 6, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 4, false);
    cath_ring(c, CATH_ROSE_X, CATH_ROSE_Y, 5, true);

    /* Twelve integer-sine spokes form original radial stone tracery. */
    for (int i = 0; i < 12; i++) {
        uint32_t phase = (uint32_t)i * 32u / 12u;
        int dx = kso_sin32(phase) * 24 / 127;
        int dy = kso_sin32(phase + 8u) * 24 / 127;
        kso_line(c, CATH_ROSE_X, CATH_ROSE_Y,
                 CATH_ROSE_X + dx, CATH_ROSE_Y + dy, true);
    }
    kso_fill_circle(c, CATH_ROSE_X, CATH_ROSE_Y, 4, true);
    kso_fill_circle(c, CATH_ROSE_X, CATH_ROSE_Y, 2, false);
    kso_px(c, CATH_ROSE_X, CATH_ROSE_Y, true);
}

/* Regular dither keeps the fan legible; sine phase controls its brightness. */
static void cath_rays(kso_canvas_t *c, uint32_t t, int energy) {
    for (int i = 0; i < 7; i++) {
        int x0 = CATH_ROSE_X + (i - 3) * 3;
        int y0 = 68;
        int x1 = 2 + i * 10;
        int y1 = 105;
        int steps = y1 - y0;
        int shimmer = (kso_sin32(t / 190u + (uint32_t)i * 4u) + 127) / 8;
        for (int j = 0; j <= steps; j++) {
            int x = x0 + (x1 - x0) * j / steps;
            int y = y0 + j;
            uint32_t h = cath_hash((uint32_t)j * 37u + (uint32_t)i * 101u + 17u);
            bool core = (j & 1) == 0 || j % 9 == 0;
            bool bright = shimmer > 18 && j % 3 != 0;
            if (core || bright) {
                kso_px(c, x, y, true);
                if (energy > 7 && (j & 1) == 0) kso_px(c, x + 1, y, true);
            }
            if ((j & 3) == 0 && (int)(h & 255u) < energy * 2 + shimmer / 3) {
                kso_px(c, x + 1, y, true);
            }
        }
    }
}

static void cath_interior_frame(kso_canvas_t *c) {
    /* One broad pointed arch leaves the rose tracery unobstructed. */
    kso_line(c, 2, 74, 2, 34, true);
    kso_line(c, 2, 34, 32, 8, true);
    kso_line(c, 32, 8, 62, 34, true);
    kso_line(c, 62, 34, 62, 74, true);

    /* Heavy side columns and their capitals frame the interior view. */
    kso_vline(c, 2, 35, 70, true);
    kso_vline(c, 3, 35, 70, true);
    kso_vline(c, 60, 35, 70, true);
    kso_vline(c, 61, 35, 70, true);
    for (int y = 40; y < 100; y += 12) {
        kso_hline(c, 1, y, 5, true);
        kso_hline(c, 58, y, 5, true);
    }
    kso_hline(c, 0, 105, 64, true);
    kso_hline(c, 5, 106, 54, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = cath_clock(s);
    int energy = cath_energy(s, 0u);
    /* Follow-through: the rays sample the surge 100 ms late and settle one
     * frame after the rose window (the hero) does. */
    int ray_energy = cath_energy(s, 100u);
    kso_draw_text_centered(c, 32, 1, "SANCTUM", true);
    cath_interior_frame(c);
    cath_rays(c, t, ray_energy);
    cath_rose(c, t, energy);

    kso_draw_text(c, 2, 109, "FAITH", true);
    cath_draw_u8(c, 45, 109, s->wpm);
    kso_rect(c, 4, 119, 56, 7, true);
    int faith = (int)s->wpm;
    if (faith > 100) faith = 100;
    kso_fill_rect(c, 6, 121, 52 * faith / 100, 3, true);
    for (int i = 1; i < 10; i++) {
        int x = 6 + i * 52 / 10;
        kso_vline(c, x, 121, 3, false);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
