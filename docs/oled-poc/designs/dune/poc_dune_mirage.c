// Animation: balanced
/*
 * PoC 54 — "Heat Mirage" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every pixel is derived from now_ms and the state snapshot; this file
 * keeps no persistent state. A recent press briefly raises shimmer amplitude.
 * All artwork is original geometric pixel work.
 *
 * Left:  a huge low sun and thin dune horizon. A tiny dark harvester is
 *        duplicated into sparse ghost slices, each row displaced by sin32;
 *        dashed heat bands and ground glints drift above and below it.
 * Right: a ground-level traveler approaches an original line-built oasis.
 *        Palm fronds, trunk, perspective lines, and a dashed water ellipse
 *        dissolve into shifting segments. The layer name is the destination;
 *        WPM sets shimmer intensity and drives the small intensity meter.
 *
 * Motion: ease-in-out family for the hero move. HERO: the traveler's
 * approach — eased (ease_in_out) across the 12 s cycle so it accelerates out
 * of the dust and decelerates into the oasis, with a 100 ms anticipation
 * crouch at each restart, a 2 px sine arc perpendicular to the path, and
 * 500 ms Bayer fade-in/out at the loop seam. SUPPORT: heat bands, ghost
 * slices and the oasis shimmer run on 100 ms-quantized sines. STAGGER +
 * FOLLOW-THROUGH: the harvester's two ghost slices take the press shimmer
 * 100 ms apart (attack) and release it 100 ms apart, so trailing ghosts
 * settle after the main silhouette; each transition is a 200 ms
 * ease_out/ease_in Bayer fade through the 4x4 dither instead of a binary
 * pop. TEXTURE: dune lines and ground glints hold a slow drift. All
 * durations are multiples of 100 ms; exactly one hero per frame.
 */
#include "oled_canvas.h"

#define DM_RECENT_MS 1600u
#define DM_APPROACH_MS 12000u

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

/* Original 16x12 harvester/tower mask, row-major MSB-first 1bpp. */
static const uint8_t DM_MACHINE[24] = {
    0x01, 0x80, /* .......##....... */
    0x03, 0xC0, /* ......####...... */
    0x03, 0xC0, /* ......####...... */
    0x0F, 0xF0, /* ....########.... */
    0x01, 0x98, /* .......##..##... */
    0x01, 0x80, /* .......##....... */
    0x0F, 0xF0, /* ....########.... */
    0x1F, 0xF8, /* ...##########... */
    0x3F, 0xFC, /* ..############.. */
    0x7F, 0xFE, /* .##############. */
    0x7F, 0xFE, /* .##############. */
    0x66, 0x66, /* .##..##..##..##. */
};

/* Original 8x12 traveler frames: cloak, head, staff hand, alternating feet. */
static const uint8_t DM_TRAVELER_A[12] = {
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x7E, /* .######. */
    0x7E, /* .######. */
    0x7E, /* .######. */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x24, /* ..#..#.. */
    0x42, /* .#....#. */
};

static const uint8_t DM_TRAVELER_B[12] = {
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x3C, /* ..####.. */
    0x7E, /* .######. */
    0x7E, /* .######. */
    0x7E, /* .######. */
    0x3C, /* ..####.. */
    0x3C, /* ..####.. */
    0x18, /* ...##... */
    0x18, /* ...##... */
    0x24, /* ..#..#.. */
};

static uint32_t dm_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static bool recent_press(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    return s->last_press_ms != 0u && age < DM_RECENT_MS;
}

/* The distant machine normally moves by at most one pixel per row. */
static int left_amplitude(const kso_state_t *s) {
    return recent_press(s) ? 2 : 1;
}

/* WPM sets the oasis shimmer baseline; a fresh press adds one more step. */
static int right_amplitude(const kso_state_t *s) {
    int amp = 1 + (int)(s->wpm / 32u);
    if (recent_press(s)) amp++;
    if (amp > 4) amp = 4;
    return amp;
}

/* STAGGER + FOLLOW-THROUGH for the grouped ghost slices: ghost g takes the
 * press shimmer one frame (100 ms) after the previous slice and releases it
 * one frame later too, so trailing ghosts settle after the main silhouette.
 * Returns an eased 0..16 Bayer boost (200 ms ease_out attack, 200 ms
 * ease_in release). */
static int ghost_boost(const kso_state_t *s, int ghost) {
    if (s->last_press_ms == 0u) return 0;
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t delay = (uint32_t)ghost * 100u;
    if (age < delay) return 0;
    uint32_t t = age - delay;
    if (t < 200u) return (ease_out(progress256(t, 200u)) * 16) / 256;
    uint32_t rel = DM_RECENT_MS + delay;
    if (age < rel) return 16;
    if (age < rel + 200u) {
        return 16 - (ease_in(progress256(age - rel, 200u)) * 16) / 256;
    }
    return 0;
}

/* A thin integer-sine dune ridge, optionally clearing the ground below it. */
static void dune_line(kso_canvas_t *c, int base_y, uint32_t phase,
                      int amp, bool clear_below) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int dy = (kso_sin32(phase + (uint32_t)x / 3u) * amp) / 127;
        int y = base_y + dy;
        kso_px(c, x, y, true);
        if (clear_below && y + 1 < (int)KSO_HEIGHT) {
            kso_vline(c, x, y + 1, (int)KSO_HEIGHT - y - 1, false);
        }
    }
}

/* Deterministic dash lengths with a different sine displacement per band. */
static void heat_bands(kso_canvas_t *c, uint32_t now_ms, int amp,
                       int y0, int count) {
    for (int band = 0; band < count; band++) {
        int y = y0 + band * 8;
        for (int x = 0; x < (int)KSO_WIDTH; x += 8) {
            uint32_t h = dm_hash((uint32_t)x + (uint32_t)band * 19u);
            uint32_t phase = now_ms / 200u + (uint32_t)band * 5u +
                             (uint32_t)x / 8u;
            int dx = (kso_sin32(phase) * amp) / 127;
            int start = x + (int)(h & 3u) + dx;
            int len = 3 + (int)((h >> 2) & 3u);
            kso_hline(c, start, y, len, true);
        }
    }
}

/* Blit one sprite row at a time so each horizontal slice can shift
 * independently; `level` gates every pixel through the Bayer dither so
 * ghost slices fade instead of popping. */
static void sliced_mask(kso_canvas_t *c, int x, int y, int w, int h,
                        const uint8_t *rows, uint32_t phase, int amp,
                        bool on, int level, bool sparse) {
    int stride = (w + 7) / 8;
    for (int row = 0; row < h; row++) {
        if (sparse && (((uint32_t)row + (phase >> 2)) & 1u) == 0u) continue;
        int dx = (kso_sin32(phase + (uint32_t)row * 3u) * amp) / 127;
        for (int i = 0; i < w; i++) {
            if (rows[row * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7)))
                dither_px(c, x + dx + i, y + row, level, on);
        }
    }
}

/* Dark main silhouette plus two Bayer-faded one-pixel ghost displacements.
 * The ghosts take the press shimmer on a 100 ms stagger and release it in
 * the same order (follow-through), fading through the dither, not popping. */
static void harvester(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms / 100u;
    int amp = left_amplitude(s);
    int boost0 = ghost_boost(s, 1);
    int boost1 = ghost_boost(s, 2);
    sliced_mask(c, 24, 82, 16, 12, DM_MACHINE, phase, amp, false, 16, false);
    sliced_mask(c, 22, 81, 16, 12, DM_MACHINE, phase + 7u, 1, false,
                6 + (boost0 * 10) / 16, true);
    sliced_mask(c, 26, 83, 16, 12, DM_MACHINE, phase + 13u, 1, false,
                4 + (boost1 * 12) / 16, true);
}

/* Integer-interpolated line made from short, independently shifted dashes. */
static void mirage_line(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                        uint32_t now_ms, uint32_t seed, int amp) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int steps = adx > ady ? adx : ady;
    if (steps == 0) {
        kso_px(c, x0, y0, true);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        uint32_t h = dm_hash((uint32_t)i + seed * 17u);
        if (i % 3 == 2) continue;
        if ((h + now_ms / 300u) % 11u == 0u) continue;
        int x = x0 + dx * i / steps;
        int y = y0 + dy * i / steps;
        uint32_t phase = now_ms / 200u + seed + (uint32_t)i / 2u;
        int shift = (kso_sin32(phase) * amp) / 127;
        kso_hline(c, x + shift, y, 2, true);
    }
}

/* A 32-point integer-sine ellipse whose dashes move and drop out with heat. */
static void water_ellipse(kso_canvas_t *c, int cx, int cy, int rx, int ry,
                          uint32_t now_ms, int amp) {
    for (uint32_t i = 0; i < 32u; i++) {
        uint32_t h = dm_hash(i + 73u);
        if ((h & 7u) < (uint32_t)(amp - 1)) continue;
        if ((h + now_ms / 200u) % 9u == 0u) continue;
        int x = cx + (kso_sin32(i + 8u) * rx) / 127;
        int y = cy + (kso_sin32(i) * ry) / 127;
        int dx = (kso_sin32(now_ms / 200u + i * 3u) * amp) / 127;
        kso_hline(c, x + dx, y, 2 + (int)(h & 1u), true);
    }
    /* Broken inner ripples keep the ellipse readable as water. */
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t h = dm_hash(i + 101u);
        if ((h & 7u) < (uint32_t)(amp - 1)) continue;
        int x = cx - 14 + (int)i * 5;
        int y = cy - 2 + (int)(i & 1u) * 3;
        int dx = (kso_sin32(now_ms / 200u + i * 7u) * amp) / 127;
        kso_hline(c, x + dx, y, 3 + (int)(h & 1u), true);
    }
}

static void oasis(kso_canvas_t *c, const kso_state_t *s, int amp) {
    uint32_t now = s->now_ms;
    /* Two trunk rails and seven radial fronds form a geometric palm. */
    mirage_line(c, 40, 52, 45, 84, now, 1u, amp);
    mirage_line(c, 42, 53, 47, 84, now, 2u, amp);
    mirage_line(c, 40, 52, 23, 44, now, 3u, amp);
    mirage_line(c, 40, 52, 29, 34, now, 4u, amp);
    mirage_line(c, 40, 52, 40, 30, now, 5u, amp);
    mirage_line(c, 40, 52, 53, 34, now, 6u, amp);
    mirage_line(c, 40, 52, 60, 45, now, 7u, amp);
    mirage_line(c, 40, 52, 54, 55, now, 8u, amp);
    mirage_line(c, 40, 52, 28, 55, now, 9u, amp);
    water_ellipse(c, 40, 92, 22, 6, now, amp);
}

static void traveler(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cycle = s->now_ms % DM_APPROACH_MS;
    /* HERO: eased (ease_in_out) approach — accelerates out of the dust and
     * decelerates into the oasis. 500 ms Bayer fades at both ends of the
     * cycle hide the loop restart, and a 100 ms crouch anticipates each
     * new approach. */
    int p = progress256(cycle, DM_APPROACH_MS);
    int t = ease_in_out(p);
    int approach = t * 21 / 256;
    int bob = kso_sin32(s->now_ms / 200u) / 127;
    /* Arc: a 2 px sine bulge perpendicular to the approach path (half-period
     * over the cycle, zero at both ends) keeps the walk organic. */
    int arc = (kso_sin32((uint32_t)(p / 16)) * 2) / 127;
    int x = 8 + approach / 2 + arc;
    int y = 104 - approach + bob;
    int level = 16;
    const uint8_t *sprite;
    if (cycle < 100u) y += 1; /* anticipation: 1-frame crouch */
    if (cycle < 500u) level = (int)(cycle * 16u / 500u);
    else if (cycle > DM_APPROACH_MS - 500u)
        level = (int)((DM_APPROACH_MS - cycle) * 16u / 500u);
    sprite = ((s->now_ms / 200u) & 1u) != 0u
                                ? DM_TRAVELER_B : DM_TRAVELER_A;
    for (int j = 0; j < 12; j++) {
        for (int i = 0; i < 8; i++) {
            if (sprite[j] & (uint8_t)(0x80u >> i))
                dither_px(c, x + i, y + j, level, true);
        }
    }
    if (level >= 16) kso_line(c, x + 7, y + 3, x + 8, y + 11, true);
}

/* Unsigned decimal, no padding; at most ten digits plus the terminator. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int pos = 10;
    buf[pos] = '\0';
    do {
        buf[--pos] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);
    kso_draw_text(c, x, y, buf + pos, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int amp = left_amplitude(s);
    kso_draw_text_centered(c, 32, 3, "HEAT", true);
    kso_draw_text_centered(c, 32, 12, "MIRAGE", true);
    heat_bands(c, s->now_ms, amp, 25, 3);

    kso_fill_circle(c, 32, 70, 26, true);
    harvester(c, s);
    dune_line(c, 98, 0u, 2, true);
    dune_line(c, 107, 9u, 3, false);

    /* Sparse deterministic ground glints drift on a slower sine. */
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t h = dm_hash(i + 41u);
        int x = (int)(h & 63u);
        int y = 112 + (int)((h >> 6) & 3u) * 3;
        int dx = (kso_sin32(s->now_ms / 200u + i * 3u) * amp) / 127;
        kso_hline(c, x + dx, y, 2 + (int)((h >> 4) & 1u), true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int amp = right_amplitude(s);
    const char *destination = s->layer_name[0] ? s->layer_name : "OASIS";
    kso_draw_text_centered(c, 32, 2, "DEST", true);
    kso_draw_marquee_centered(c, 1, 62, 11, destination, s->now_ms, true);
    heat_bands(c, s->now_ms, amp, 24, 1);

    dune_line(c, 84, 5u, 2, true);
    mirage_line(c, 2, 116, 32, 86, s->now_ms, 20u, 1);
    mirage_line(c, 62, 116, 50, 86, s->now_ms, 21u, 1);
    oasis(c, s, amp);
    traveler(c, s);

    kso_draw_text(c, 2, 119, "WPM", true);
    draw_u32(c, 22, 119, s->wpm);
    int level = (int)(s->wpm / 52u);
    if (level > 5) level = 5;
    for (int i = 0; i < 5; i++) {
        int x = 44 + i * 4;
        if (i < level) kso_fill_rect(c, x, 119, 2, 7, true);
        else kso_hline(c, x, 125, 2, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
