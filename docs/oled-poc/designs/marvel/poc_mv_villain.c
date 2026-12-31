// Animation: balanced
/*
 * PoC 225 — "Villain Glow" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every frame is derived from now_ms and the state snapshot; no mutable
 * state is kept. WPM densifies the aura and thickens the eye glow, a recent
 * press adds a surge, and any held modifier overcharges both effects.
 *
 * Left:  an original geometric hooded villain on a two-step dais. A sparse
 *        checker halo breathes around the cloak; angular eye slits gain a
 *        dithered halo and extra rows as typing power rises.
 * Right: a 32-segment doom ring depletes over 60 s around a seconds readout.
 *        "YOUR CITY FALLS" and "KNEEL TO POWER" alternate as scrolling
 *        monologues above the WPM feed and a ten-segment aura power meter.
 *
 * All artwork is original geometric pixel art; no franchise sprites, logos,
 * character designs, or emblems are reproduced.
 */
#include "oled_canvas.h"

#define VILLAIN_DOOM_MS   60000u
#define VILLAIN_SEGMENTS  32u
#define VILLAIN_RECENT_MS 1200u
#define VILLAIN_MAX_WPM   120u

/* Deterministic 8-bit hash for stable dither placement. */
static uint32_t villain_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static bool villain_recent_press(const kso_state_t *s) {
    return s->last_press_ms != 0u &&
           s->now_ms - s->last_press_ms < VILLAIN_RECENT_MS;
}

/* Shared typing power, 0..10, for the aura, eyes, and right-hand meter. */
static int villain_power(const kso_state_t *s) {
    uint32_t wpm = s->wpm;
    if (wpm > VILLAIN_MAX_WPM) wpm = VILLAIN_MAX_WPM;
    int power = (int)(wpm * 8u / VILLAIN_MAX_WPM);
    if (villain_recent_press(s)) power += 2;
    if (s->mods != 0u) power += 1;
    if (power > 10) power = 10;
    return power;
}

static bool villain_inside_ellipse(int dx, int dy, int rx, int ry) {
    return dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry;
}

/* Elliptical checker annulus: sine breath changes its radius and density. */
static void villain_aura(kso_canvas_t *c, const kso_state_t *s, int power) {
    int wave = kso_sin32(s->now_ms / 180u);
    int rx = 30 + wave * 3 / 127;
    int ry = 46 + wave * 4 / 127;
    uint32_t threshold = 26u + (uint32_t)power * 20u +
                         (uint32_t)((wave + 127) / 16);
    uint32_t checker_shift = (s->now_ms / 240u) & 1u;

    for (int y = 15; y <= 111; y++) {
        for (int x = 0; x < 64; x++) {
            int dx = x - 32;
            int dy = y - 63;
            if (!villain_inside_ellipse(dx, dy, rx, ry)) continue;
            if (villain_inside_ellipse(dx, dy, 18, 33)) continue;
            if (((unsigned)x + (unsigned)y + checker_shift) % 2u != 0u) continue;
            uint32_t h = villain_hash((uint32_t)y * 64u + (uint32_t)x);
            if (h < threshold) kso_px(c, x, y, true);
        }
    }
}

/* Original 32x36 pointed hood, row-major MSB-first 1bpp. */
static const uint8_t VILLAIN_HOOD[36 * 4] = {
    0x00u, 0x03u, 0xC0u, 0x00u,
    0x00u, 0x0Fu, 0xF0u, 0x00u,
    0x00u, 0x3Fu, 0xFCu, 0x00u,
    0x00u, 0x7Fu, 0xFEu, 0x00u,
    0x00u, 0xFFu, 0xFFu, 0x00u,
    0x01u, 0xFFu, 0xFFu, 0x80u,
    0x03u, 0xFFu, 0xFFu, 0xC0u,
    0x07u, 0xFFu, 0xFFu, 0xE0u,
    0x0Fu, 0xFFu, 0xFFu, 0xF0u,
    0x0Fu, 0xFFu, 0xFFu, 0xF0u,
    0x1Fu, 0xFFu, 0xFFu, 0xF8u,
    0x1Fu, 0xFFu, 0xFFu, 0xF8u,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x7Fu, 0xFFu, 0xFFu, 0xFEu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x3Fu, 0xFFu, 0xFFu, 0xFCu,
    0x1Fu, 0xFFu, 0xFFu, 0xF8u,
    0x1Fu, 0xFFu, 0xFFu, 0xF8u,
    0x0Fu, 0xFFu, 0xFFu, 0xF0u,
    0x0Fu, 0xFFu, 0xFFu, 0xF0u,
    0x07u, 0xFFu, 0xFFu, 0xE0u,
    0x03u, 0xFFu, 0xFFu, 0xC0u,
    0x01u, 0xFFu, 0xFFu, 0x80u
};

static void villain_cloak(kso_canvas_t *c) {
    /* A widening trapezoid makes a heavy cloak without a copied sprite. */
    for (int y = 59; y <= 100; y++) {
        int half = 11 + (y - 59) * 12 / 41;
        kso_hline(c, 32 - half, y, half * 2 + 1, true);
    }

    /* High pointed collar and three carved folds. */
    kso_line(c, 18, 68, 12, 55, true);
    kso_line(c, 20, 69, 15, 57, true);
    kso_line(c, 46, 68, 52, 55, true);
    kso_line(c, 44, 69, 49, 57, true);
    kso_line(c, 25, 70, 20, 96, false);
    kso_line(c, 32, 72, 32, 97, false);
    kso_line(c, 39, 70, 44, 96, false);
    kso_line(c, 27, 60, 32, 69, false);
    kso_line(c, 37, 60, 32, 69, false);
}

/* Dark face opening, then power-dependent dither and angular eye slits. */
static void villain_eyes(kso_canvas_t *c, const kso_state_t *s, int power) {
    kso_fill_circle(c, 32, 45, 10, false);
    kso_fill_rect(c, 23, 45, 18, 14, false);

    int pulse = kso_sin32(s->now_ms / 150u + 8u);
    uint32_t glow = (uint32_t)power * 16u;
    if (power > 0 && pulse > 80) glow += 12u;
    uint32_t shift = (s->now_ms / 240u) & 1u;

    for (int eye = 0; eye < 2; eye++) {
        int cx = eye == 0 ? 26 : 38;
        for (int dy = -3; dy <= 3; dy++) {
            for (int dx = -4; dx <= 4; dx++) {
                if (dx * dx + dy * dy > 16) continue;
                int x = cx + dx;
                int y = 46 + dy;
                if (((unsigned)x + (unsigned)y + shift) % 2u != 0u) continue;
                uint32_t h = villain_hash((uint32_t)y * 64u + (uint32_t)x + 911u);
                if (h < glow) kso_px(c, x, y, true);
            }
        }
    }

    kso_line(c, 23, 44, 29, 47, true);
    kso_line(c, 35, 47, 41, 44, true);
    if (power >= 3) {
        kso_line(c, 23, 45, 29, 48, true);
        kso_line(c, 35, 48, 41, 45, true);
    }
    if (power >= 7) {
        kso_line(c, 24, 46, 29, 49, true);
        kso_line(c, 35, 49, 40, 46, true);
    }
}

static void villain_dais(kso_canvas_t *c, const kso_state_t *s, int power) {
    kso_fill_round_rect(c, 11, 99, 42, 7, 2, true);
    kso_fill_round_rect(c, 5, 106, 54, 8, 2, true);
    kso_hline(c, 15, 102, 34, false);
    kso_hline(c, 9, 109, 46, false);
    kso_hline(c, 2, 116, 60, true);

    /* Original diamond power jewel; typing lights its center. */
    kso_line(c, 32, 99, 29, 102, false);
    kso_line(c, 29, 102, 32, 105, false);
    kso_line(c, 32, 105, 35, 102, false);
    kso_line(c, 35, 102, 32, 99, false);
    if (power >= 3 && kso_sin32(s->now_ms / 170u) > -40) {
        kso_fill_rect(c, 31, 101, 3, 3, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int power = villain_power(s);
    villain_aura(c, s, power);
    villain_cloak(c);
    kso_blit_mask(c, 16, 26, 32, 36, VILLAIN_HOOD, true);
    villain_eyes(c, s, power);
    villain_dais(c, s, power);
    kso_draw_text_centered(c, 32, 2, "VILLAIN", true);
    kso_draw_text_centered(c, 32, 120, "GLOW", true);
}

/* Unsigned decimal, no padding. */
static void villain_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* Thirty-two radial ticks; one disappears every 1.875 s. */
static void villain_doom_ring(kso_canvas_t *c, uint32_t phase) {
    uint32_t spent = phase * VILLAIN_SEGMENTS / VILLAIN_DOOM_MS;
    uint32_t remaining = VILLAIN_SEGMENTS - spent;

    for (uint32_t i = 0; i < VILLAIN_SEGMENTS; i++) {
        if (i >= remaining) continue;
        int outer = 25;
        int inner = (i & 7u) == 0u ? 20 : 23;
        int sx = kso_sin32(i);
        int sy = kso_sin32(i + 8u);
        kso_line(c, 32 + sx * outer / 127, 42 - sy * outer / 127,
                 32 + sx * inner / 127, 42 - sy * inner / 127, true);
    }

    uint32_t seconds = 60u - phase / 1000u;
    char buf[3] = {
        (char)('0' + (seconds / 10u) % 10u),
        (char)('0' + seconds % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 36, buf, true);
    kso_draw_text_centered(c, 32, 47, "SEC", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int power = villain_power(s);
    uint32_t phase = s->now_ms % VILLAIN_DOOM_MS;
    const char *monologue = ((s->now_ms / 4000u) & 1u) == 0u
                                ? "YOUR CITY FALLS" : "KNEEL TO POWER";

    kso_draw_text_centered(c, 32, 2, "DOOM CLOCK", true);
    villain_doom_ring(c, phase);
    kso_draw_text_centered(c, 32, 73, "MONOLOGUE", true);
    kso_draw_marquee_centered(c, 2, 60, 85, monologue, s->now_ms, true);

    kso_hline(c, 2, 96, 60, true);
    kso_draw_text_centered(c, 32, 100,
                           villain_recent_press(s) ? "SURGE!" : "AURA FEED", true);
    kso_draw_text(c, 4, 112, "WPM", true);
    villain_draw_u32(c, 44, 112, s->wpm);

    for (int i = 0; i < 10; i++) {
        int x = 4 + i * 6;
        if (i < power) kso_fill_rect(c, x, 122, 4, 3, true);
        else kso_hline(c, x, 124, 4, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
