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
 */
#include "oled_canvas.h"

#define DM_RECENT_MS 1600u
#define DM_APPROACH_MS 12000u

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
            uint32_t phase = now_ms / 150u + (uint32_t)band * 5u +
                             (uint32_t)x / 8u;
            int dx = (kso_sin32(phase) * amp) / 127;
            int start = x + (int)(h & 3u) + dx;
            int len = 3 + (int)((h >> 2) & 3u);
            kso_hline(c, start, y, len, true);
        }
    }
}

/* Blit one sprite row at a time so each horizontal slice can shift independently. */
static void sliced_mask(kso_canvas_t *c, int x, int y, int w, int h,
                        const uint8_t *rows, uint32_t phase, int amp,
                        bool on, bool sparse) {
    int stride = (w + 7) / 8;
    for (int row = 0; row < h; row++) {
        if (sparse && (((uint32_t)row + (phase >> 2)) & 1u) == 0u) continue;
        int dx = (kso_sin32(phase + (uint32_t)row * 3u) * amp) / 127;
        kso_blit_mask(c, x + dx, y + row, w, 1, rows + row * stride, on);
    }
}

/* Dark main silhouette plus two sparse one-pixel ghost displacements. */
static void harvester(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms / 140u;
    int amp = left_amplitude(s);
    sliced_mask(c, 24, 82, 16, 12, DM_MACHINE, phase, amp, false, false);
    sliced_mask(c, 22, 81, 16, 12, DM_MACHINE, phase + 7u, 1, false, true);
    sliced_mask(c, 26, 83, 16, 12, DM_MACHINE, phase + 13u, 1, false, true);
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
        if ((h + now_ms / 260u) % 11u == 0u) continue;
        int x = x0 + dx * i / steps;
        int y = y0 + dy * i / steps;
        uint32_t phase = now_ms / 170u + seed + (uint32_t)i / 2u;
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
        if ((h + now_ms / 240u) % 9u == 0u) continue;
        int x = cx + (kso_sin32(i + 8u) * rx) / 127;
        int y = cy + (kso_sin32(i) * ry) / 127;
        int dx = (kso_sin32(now_ms / 140u + i * 3u) * amp) / 127;
        kso_hline(c, x + dx, y, 2 + (int)(h & 1u), true);
    }
    /* Broken inner ripples keep the ellipse readable as water. */
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t h = dm_hash(i + 101u);
        if ((h & 7u) < (uint32_t)(amp - 1)) continue;
        int x = cx - 14 + (int)i * 5;
        int y = cy - 2 + (int)(i & 1u) * 3;
        int dx = (kso_sin32(now_ms / 160u + i * 7u) * amp) / 127;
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
    int approach = (int)(cycle * 21u / DM_APPROACH_MS);
    int bob = kso_sin32(s->now_ms / 180u) / 127;
    int x = 8 + approach / 2;
    int y = 104 - approach + bob;
    const uint8_t *sprite = ((s->now_ms / 160u) & 1u) != 0u
                                ? DM_TRAVELER_B : DM_TRAVELER_A;
    kso_blit_mask(c, x, y, 8, 12, sprite, true);
    kso_line(c, x + 7, y + 3, x + 8, y + 11, true);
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
