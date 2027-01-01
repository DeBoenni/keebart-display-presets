// Animation: events
/*
 * PoC 225 - "Team Assembly" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraw on key/status changes. Four original geometric hero
 * archetypes are outlined at rest and checkerboard-filled while their modifier
 * is held: SHIFT=caped, CTRL=masked, GUI=armored, ALT=hammer. Lock bits light
 * a fifth reserve slot. There is no persistent mutable state, heap, float math,
 * device access, sleep, or polling. Long layer names sample the marquee from
 * now_ms when the host redraws an event.
 *
 * Left:  four silhouettes in a row with emblem pips, active dither fills and
 *        a RESERVE panel whose LEDs show NUM, CAPS, SCROLL and CAPS_WORD.
 * Right: CAPE/MASK/ARMOR/HRMR roster rows with ON/OFF text and pips, a reserve
 *        lock summary, fixed-width WPM and the current layer name.
 *
 * Motion: decelerate (ease-out) Bayer fade-ins on activation. Hero = the
 *         staggered power-up fill of the active silhouette; support = emblem
 *         pips, roster state pips, reserve LEDs; texture = none (events-mode
 *         status panel holds still between events — restraint). Anticipation:
 *         active figures dip 1 px for the first 100 ms after a press.
 *         Follow-through: roster pips and reserve LEDs Bayer-fade in one
 *         100 ms frame after their row's slot. Stagger: hero fills power up
 *         100 ms apart (cap 300 ms). Arcs are intentionally omitted: status
 *         telemetry must not fly (spec restraint). All durations are
 *         multiples of 100 ms.
 */
#include "oled_canvas.h"

#define TEAM_W 16
#define TEAM_H 52
#define TEAM_COUNT 4u
#define FIGURE_Y 32

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Ease-out on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
 * ordered dither simulates opacity on the 1-bit panel.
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

/* Eased 1..16 Bayer level for a fade starting at `start` and lasting `span`
 * ms; 0 before the start, 16 after the span. */
static int fade_level(uint32_t age, uint32_t start, uint32_t span) {
    if (age < start) return 0;
    if (age >= start + span) return 16;
    return ease_out((int)((age - start) * 256u / span)) * 15 / 256 + 1;
}

/* Wrap-safe age of the most recent press; UINT32_MAX when none yet. */
static uint32_t team_press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u && s->left_presses == 0u &&
        s->right_presses == 0u) {
        return UINT32_MAX;
    }
    return s->now_ms - s->last_press_ms;
}

/* Original 16x52 silhouettes and contours, row-major MSB-first 1bpp. */
static const uint8_t CAPE_SOLID[TEAM_H * 2] = {
    0x00, 0x00, 0x01, 0x00, /* rows 00-01 */
    0x07, 0xC0, 0x0F, 0xE0, /* rows 02-03 */
    0x0F, 0xE0, 0x1F, 0xF0, /* rows 04-05 */
    0x0F, 0xE0, 0x0F, 0xE0, /* rows 06-07 */
    0x07, 0xC0, 0x03, 0xC0, /* rows 08-09 */
    0x07, 0xE0, 0x07, 0xE0, /* rows 10-11 */
    0x0F, 0xF0, 0x0F, 0xF0, /* rows 12-13 */
    0x0F, 0xF0, 0x1F, 0xF8, /* rows 14-15 */
    0x1F, 0xF8, 0x1F, 0xFC, /* rows 16-17 */
    0x3F, 0xFC, 0x3F, 0xFE, /* rows 18-19 */
    0x3F, 0xFE, 0x3F, 0xFE, /* rows 20-21 */
    0x3F, 0xFE, 0x7F, 0xFE, /* rows 22-23 */
    0x7F, 0xFE, 0x7F, 0xFE, /* rows 24-25 */
    0x7F, 0xFE, 0xFF, 0xFF, /* rows 26-27 */
    0x7F, 0xFE, 0x3F, 0xFE, /* rows 28-29 */
    0x3F, 0xFE, 0x3F, 0xFE, /* rows 30-31 */
    0x3F, 0xFE, 0x3F, 0xFE, /* rows 32-33 */
    0x3F, 0xFE, 0x3F, 0xFE, /* rows 34-35 */
    0x3F, 0xEE, 0x3F, 0xFE, /* rows 36-37 */
    0x3F, 0xFE, 0x3E, 0x7E, /* rows 38-39 */
    0x3E, 0x7E, 0x3E, 0x7E, /* rows 40-41 */
    0x3E, 0x76, 0x7E, 0x76, /* rows 42-43 */
    0x3E, 0x76, 0x3E, 0x74, /* rows 44-45 */
    0x1E, 0x74, 0x1E, 0x78, /* rows 46-47 */
    0x1E, 0x78, 0x1E, 0x78, /* rows 48-49 */
    0x1E, 0x78, 0x1E, 0x78, /* rows 50-51 */
};
static const uint8_t CAPE_OUTLINE[TEAM_H * 2] = {
    0x00, 0x00, 0x01, 0x00, /* rows 00-01 */
    0x06, 0xC0, 0x08, 0x20, /* rows 02-03 */
    0x08, 0x20, 0x10, 0x10, /* rows 04-05 */
    0x08, 0x20, 0x08, 0x20, /* rows 06-07 */
    0x04, 0x40, 0x02, 0x40, /* rows 08-09 */
    0x04, 0x20, 0x04, 0x20, /* rows 10-11 */
    0x08, 0x10, 0x09, 0x10, /* rows 12-13 */
    0x09, 0x10, 0x11, 0x08, /* rows 14-15 */
    0x11, 0x08, 0x19, 0x14, /* rows 16-17 */
    0x29, 0x14, 0x29, 0x12, /* rows 18-19 */
    0x29, 0x12, 0x29, 0x12, /* rows 20-21 */
    0x29, 0x12, 0x51, 0x0A, /* rows 22-23 */
    0x51, 0x0A, 0x51, 0x0A, /* rows 24-25 */
    0x50, 0x0A, 0x97, 0xE9, /* rows 26-27 */
    0x50, 0x0A, 0x30, 0x0A, /* rows 28-29 */
    0x30, 0x0A, 0x30, 0x0A, /* rows 30-31 */
    0x30, 0x0A, 0x30, 0x0A, /* rows 32-33 */
    0x30, 0x0A, 0x20, 0x16, /* rows 34-35 */
    0x20, 0x2E, 0x20, 0x16, /* rows 36-37 */
    0x21, 0x86, 0x22, 0x46, /* rows 38-39 */
    0x22, 0x46, 0x22, 0x4A, /* rows 40-41 */
    0x22, 0x56, 0x42, 0x56, /* rows 42-43 */
    0x22, 0x56, 0x22, 0x54, /* rows 44-45 */
    0x12, 0x54, 0x12, 0x48, /* rows 46-47 */
    0x12, 0x48, 0x1E, 0x78, /* rows 48-49 */
    0x12, 0x48, 0x1E, 0x78, /* rows 50-51 */
};
static const uint8_t MASK_SOLID[TEAM_H * 2] = {
    0x00, 0x00, 0x01, 0x00, /* rows 00-01 */
    0x07, 0xC0, 0x0F, 0xE0, /* rows 02-03 */
    0x01, 0x80, 0x11, 0x80, /* rows 04-05 */
    0x0F, 0xE0, 0x0F, 0xE0, /* rows 06-07 */
    0x07, 0xC0, 0x03, 0xC0, /* rows 08-09 */
    0x03, 0xC0, 0x07, 0xC0, /* rows 10-11 */
    0x07, 0xE0, 0x1F, 0xF8, /* rows 12-13 */
    0x1F, 0xF8, 0x3F, 0xFC, /* rows 14-15 */
    0x3F, 0xFC, 0x3F, 0xFC, /* rows 16-17 */
    0x7F, 0xFE, 0x7F, 0xFE, /* rows 18-19 */
    0x7F, 0xFE, 0x7F, 0xFE, /* rows 20-21 */
    0xFF, 0xFF, 0xFF, 0xFF, /* rows 22-23 */
    0xFF, 0xFF, 0xF7, 0xEF, /* rows 24-25 */
    0x7F, 0xFE, 0x7C, 0x3E, /* rows 26-27 */
    0x3C, 0x3C, 0x3F, 0xFC, /* rows 28-29 */
    0x1F, 0xF8, 0x0F, 0xF0, /* rows 30-31 */
    0x07, 0xE0, 0x07, 0xE0, /* rows 32-33 */
    0x0F, 0xF0, 0x0F, 0xF0, /* rows 34-35 */
    0x0E, 0x70, 0x0E, 0x70, /* rows 36-37 */
    0x0E, 0x70, 0x0E, 0x70, /* rows 38-39 */
    0x0E, 0x70, 0x0E, 0x70, /* rows 40-41 */
    0x1E, 0x78, 0x1E, 0x78, /* rows 42-43 */
    0x1C, 0x38, 0x1C, 0x38, /* rows 44-45 */
    0x1C, 0x38, 0x3E, 0x7C, /* rows 46-47 */
    0x3E, 0x7C, 0x3E, 0x7C, /* rows 48-49 */
    0x3E, 0x7C, 0x3E, 0x7C, /* rows 50-51 */
};
static const uint8_t MASK_OUTLINE[TEAM_H * 2] = {
    0x00, 0x00, 0x01, 0x00, /* rows 00-01 */
    0x06, 0xC0, 0x0E, 0x60, /* rows 02-03 */
    0x01, 0x80, 0x11, 0x80, /* rows 04-05 */
    0x0E, 0x60, 0x08, 0x20, /* rows 06-07 */
    0x04, 0x40, 0x02, 0x40, /* rows 08-09 */
    0x02, 0x40, 0x04, 0x40, /* rows 10-11 */
    0x04, 0x20, 0x1C, 0x38, /* rows 12-13 */
    0x14, 0x28, 0x24, 0x24, /* rows 14-15 */
    0x24, 0x24, 0x27, 0xE4, /* rows 16-17 */
    0x44, 0x22, 0x42, 0x42, /* rows 18-19 */
    0x42, 0x42, 0x42, 0x42, /* rows 20-21 */
    0x82, 0x41, 0x82, 0x41, /* rows 22-23 */
    0x8A, 0x51, 0x94, 0x29, /* rows 24-25 */
    0x4B, 0xD2, 0x44, 0x22, /* rows 26-27 */
    0x24, 0x24, 0x23, 0xC4, /* rows 28-29 */
    0x10, 0x08, 0x08, 0x10, /* rows 30-31 */
    0x04, 0x20, 0x04, 0x20, /* rows 32-33 */
    0x08, 0x10, 0x09, 0x90, /* rows 34-35 */
    0x0A, 0x50, 0x0A, 0x50, /* rows 36-37 */
    0x0A, 0x50, 0x0A, 0x50, /* rows 38-39 */
    0x0A, 0x50, 0x0A, 0x50, /* rows 40-41 */
    0x12, 0x48, 0x12, 0x48, /* rows 42-43 */
    0x14, 0x28, 0x14, 0x28, /* rows 44-45 */
    0x14, 0x28, 0x22, 0x44, /* rows 46-47 */
    0x22, 0x44, 0x3E, 0x7C, /* rows 48-49 */
    0x22, 0x44, 0x3E, 0x7C, /* rows 50-51 */
};
static const uint8_t ARMOR_SOLID[TEAM_H * 2] = {
    0x00, 0x00, 0x07, 0xC0, /* rows 00-01 */
    0x07, 0xE0, 0x0F, 0xF0, /* rows 02-03 */
    0x1F, 0xF0, 0x10, 0x00, /* rows 04-05 */
    0x10, 0x00, 0x1F, 0xF0, /* rows 06-07 */
    0x1F, 0xF0, 0x0F, 0xF0, /* rows 08-09 */
    0x07, 0xE0, 0x07, 0xE0, /* rows 10-11 */
    0x07, 0xE0, 0x1F, 0xF0, /* rows 12-13 */
    0x7F, 0xFC, 0x7F, 0xFC, /* rows 14-15 */
    0x7F, 0xFC, 0x7F, 0xFC, /* rows 16-17 */
    0x7E, 0xFC, 0x7C, 0x7E, /* rows 18-19 */
    0x79, 0xBE, 0x71, 0xBE, /* rows 20-21 */
    0x79, 0xBE, 0x7C, 0x7E, /* rows 22-23 */
    0x7E, 0xFE, 0x7F, 0xFE, /* rows 24-25 */
    0x7F, 0xFE, 0x7F, 0xFE, /* rows 26-27 */
    0x78, 0x1E, 0x78, 0x1E, /* rows 28-29 */
    0x7F, 0xFE, 0x7F, 0xFE, /* rows 30-31 */
    0x7F, 0x7E, 0x7F, 0x7E, /* rows 32-33 */
    0x7F, 0x7E, 0x7F, 0x7E, /* rows 34-35 */
    0x7F, 0x7E, 0x7F, 0x7E, /* rows 36-37 */
    0x0F, 0x78, 0x0F, 0x78, /* rows 38-39 */
    0x0F, 0x78, 0x0F, 0x78, /* rows 40-41 */
    0x0F, 0x78, 0x0F, 0x78, /* rows 42-43 */
    0x0F, 0x78, 0x0F, 0x78, /* rows 44-45 */
    0x0F, 0x78, 0x1F, 0x7C, /* rows 46-47 */
    0x1F, 0x7C, 0x1F, 0x7C, /* rows 48-49 */
    0x1F, 0x7C, 0x1F, 0x7C, /* rows 50-51 */
};
static const uint8_t ARMOR_OUTLINE[TEAM_H * 2] = {
    0x00, 0x00, 0x07, 0xC0, /* rows 00-01 */
    0x05, 0x20, 0x09, 0x10, /* rows 02-03 */
    0x1F, 0xF0, 0x10, 0x00, /* rows 04-05 */
    0x10, 0x00, 0x1F, 0xF0, /* rows 06-07 */
    0x10, 0x10, 0x08, 0x10, /* rows 08-09 */
    0x04, 0x20, 0x04, 0x20, /* rows 10-11 */
    0x04, 0x20, 0x18, 0x10, /* rows 12-13 */
    0x68, 0x1C, 0x44, 0x24, /* rows 14-15 */
    0x44, 0x24, 0x7B, 0x5C, /* rows 16-17 */
    0x42, 0x84, 0x44, 0x42, /* rows 18-19 */
    0x49, 0xA2, 0x51, 0xA2, /* rows 20-21 */
    0x49, 0xA2, 0x44, 0x42, /* rows 22-23 */
    0x42, 0x82, 0x41, 0x02, /* rows 24-25 */
    0x40, 0x02, 0x47, 0xE2, /* rows 26-27 */
    0x48, 0x12, 0x48, 0x12, /* rows 28-29 */
    0x47, 0xE2, 0x40, 0x82, /* rows 30-31 */
    0x45, 0x62, 0x45, 0x62, /* rows 32-33 */
    0x45, 0x62, 0x45, 0x62, /* rows 34-35 */
    0x45, 0x62, 0x75, 0x66, /* rows 36-37 */
    0x0D, 0x68, 0x0D, 0x68, /* rows 38-39 */
    0x0D, 0x68, 0x0D, 0x68, /* rows 40-41 */
    0x0D, 0x68, 0x0D, 0x68, /* rows 42-43 */
    0x0D, 0x68, 0x0D, 0x68, /* rows 44-45 */
    0x09, 0x48, 0x11, 0x44, /* rows 46-47 */
    0x11, 0x44, 0x1F, 0x7C, /* rows 48-49 */
    0x11, 0x44, 0x1F, 0x7C, /* rows 50-51 */
};
static const uint8_t HAMMER_SOLID[TEAM_H * 2] = {
    0x00, 0x00, 0x04, 0x3C, /* rows 00-01 */
    0x1F, 0x3E, 0x3F, 0xF0, /* rows 02-03 */
    0x3F, 0xF0, 0x7F, 0xFE, /* rows 04-05 */
    0x3F, 0x8C, 0x3F, 0x8C, /* rows 06-07 */
    0x1F, 0x0C, 0x0F, 0x0C, /* rows 08-09 */
    0x0F, 0x0C, 0x0F, 0x0C, /* rows 10-11 */
    0x0F, 0x8C, 0x3F, 0xCC, /* rows 12-13 */
    0x3F, 0xEC, 0x3F, 0xEC, /* rows 14-15 */
    0x7F, 0xFC, 0x7F, 0xFC, /* rows 16-17 */
    0x7F, 0xFC, 0x7F, 0xFC, /* rows 18-19 */
    0x7F, 0xFC, 0x7F, 0xDC, /* rows 20-21 */
    0xFF, 0xDC, 0xFF, 0xDC, /* rows 22-23 */
    0xFF, 0xDC, 0xFF, 0x9C, /* rows 24-25 */
    0xFF, 0x9C, 0xFF, 0xBE, /* rows 26-27 */
    0xFF, 0x9C, 0x5F, 0xCC, /* rows 28-29 */
    0x1F, 0xCC, 0x1D, 0xCC, /* rows 30-31 */
    0x1D, 0xCC, 0x1D, 0xCC, /* rows 32-33 */
    0x1D, 0xCC, 0x1D, 0xCC, /* rows 34-35 */
    0x1D, 0xCC, 0x1D, 0xCC, /* rows 36-37 */
    0x3D, 0xEC, 0x3D, 0xE0, /* rows 38-39 */
    0x38, 0xE0, 0x38, 0xE0, /* rows 40-41 */
    0x38, 0xE0, 0x38, 0xE0, /* rows 42-43 */
    0x38, 0xE0, 0x38, 0xE0, /* rows 44-45 */
    0x38, 0xE0, 0x7D, 0xF0, /* rows 46-47 */
    0x7D, 0xF0, 0x7D, 0xF0, /* rows 48-49 */
    0x7D, 0xF0, 0x7D, 0xF0, /* rows 50-51 */
};
static const uint8_t HAMMER_OUTLINE[TEAM_H * 2] = {
    0x00, 0x00, 0x04, 0x3C, /* rows 00-01 */
    0x1B, 0x2E, 0x20, 0xD0, /* rows 02-03 */
    0x20, 0x10, 0x40, 0x7E, /* rows 04-05 */
    0x20, 0x8C, 0x20, 0x8C, /* rows 06-07 */
    0x11, 0x0C, 0x09, 0x0C, /* rows 08-09 */
    0x09, 0x0C, 0x09, 0x0C, /* rows 10-11 */
    0x08, 0x8C, 0x34, 0x4C, /* rows 12-13 */
    0x24, 0x2C, 0x24, 0x2C, /* rows 14-15 */
    0x44, 0x14, 0x44, 0x04, /* rows 16-17 */
    0x44, 0x04, 0x44, 0x04, /* rows 18-19 */
    0x44, 0x24, 0x44, 0x54, /* rows 20-21 */
    0x84, 0x54, 0x84, 0x54, /* rows 22-23 */
    0x84, 0x5C, 0x80, 0x94, /* rows 24-25 */
    0x80, 0x94, 0x9F, 0xA2, /* rows 26-27 */
    0xA0, 0x94, 0x50, 0x4C, /* rows 28-29 */
    0x12, 0x4C, 0x15, 0x4C, /* rows 30-31 */
    0x15, 0x4C, 0x15, 0x4C, /* rows 32-33 */
    0x15, 0x4C, 0x15, 0x4C, /* rows 34-35 */
    0x15, 0x4C, 0x15, 0x4C, /* rows 36-37 */
    0x25, 0x2C, 0x25, 0x20, /* rows 38-39 */
    0x28, 0xA0, 0x28, 0xA0, /* rows 40-41 */
    0x28, 0xA0, 0x28, 0xA0, /* rows 42-43 */
    0x28, 0xA0, 0x28, 0xA0, /* rows 44-45 */
    0x28, 0xA0, 0x45, 0x10, /* rows 46-47 */
    0x45, 0x10, 0x7D, 0xF0, /* rows 48-49 */
    0x45, 0x10, 0x7D, 0xF0, /* rows 50-51 */
};

/* Seven-by-five geometric pips, not franchise insignia. */
static const uint8_t TEAM_EMBLEMS[4][5] = {
    {0x82, 0x44, 0x38, 0x10, 0x10}, /* cape wings */
    {0x7C, 0xC6, 0xAA, 0xC6, 0x7C}, /* eye mask */
    {0x38, 0x7C, 0xC6, 0x7C, 0x38}, /* armor hex */
    {0x7C, 0x7C, 0x10, 0x10, 0x10}  /* hammer */
};

static const uint8_t RESERVE_SPARK[5] = {
    0x10, 0x10, 0xFE, 0x7C, 0x28
};

static const uint8_t LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};

static const char LOCK_LABELS[4][2] = {"N", "C", "S", "W"};
static const char TEAM_LETTERS[4][2] = {"C", "M", "A", "H"};

typedef struct {
    const uint8_t *solid;
    const uint8_t *outline;
    const char *label;
    uint8_t mod_bit;
} team_hero_t;

/* One mapping owns both the left fills and the right roster states. */
static const team_hero_t TEAM_HEROES[TEAM_COUNT] = {
    {CAPE_SOLID, CAPE_OUTLINE, "CAPE", KSO_MOD_SHIFT},
    {MASK_SOLID, MASK_OUTLINE, "MASK", KSO_MOD_CTRL},
    {ARMOR_SOLID, ARMOR_OUTLINE, "ARMOR", KSO_MOD_GUI},
    {HAMMER_SOLID, HAMMER_OUTLINE, "HRMR", KSO_MOD_ALT}
};

/* Fill a solid silhouette with a deterministic checkerboard, then ink its
 * contour and interior details so the active figure keeps a crisp outline.
 * `fill_level` (0..16) Bayer-fades the fill in as the hero powers up. */
static void draw_hero(kso_canvas_t *c, int x, int y, unsigned slot,
                      const team_hero_t *hero, bool active, int fill_level) {
    if (active) {
        blit_mask_dithered(c, x, y, TEAM_W, TEAM_H, hero->solid, fill_level);
        for (int dy = 0; dy < TEAM_H; dy++) {
            for (int dx = 0; dx < TEAM_W; dx++) {
                if (((dx + dy + (int)slot) & 1) == 0 &&
                    kso_get_px(c, x + dx, y + dy)) {
                    kso_px(c, x + dx, y + dy, false);
                }
            }
        }
    }
    kso_blit_mask(c, x, y, TEAM_W, TEAM_H, hero->outline, true);
}

static void draw_emblem_pip(kso_canvas_t *c, int cell_x, int y,
                            unsigned slot, bool active) {
    kso_rect(c, cell_x + 3, y, 10, 7, true);
    if (active) {
        kso_blit_mask(c, cell_x + 4, y + 1, 7, 5, TEAM_EMBLEMS[slot], true);
    }
}

/* The fifth slot is a reserve panel. Any defined lock lights its spark and
 * each individual lock bit lights one labeled LED; LEDs Bayer-fade in
 * staggered 100 ms apart after a press (follow-through). */
static void draw_reserve(kso_canvas_t *c, const kso_state_t *s, uint32_t age) {
    uint8_t defined = (uint8_t)(KSO_LOCK_NUM | KSO_LOCK_CAPS |
                                KSO_LOCK_SCROLL | KSO_LOCK_CAPS_WORD);
    bool any = (s->locks & defined) != 0u;

    kso_round_rect(c, 2, 98, 60, 28, 3, true);
    kso_rect(c, 4, 100, 9, 7, true);
    if (any) kso_blit_mask(c, 5, 101, 7, 5, RESERVE_SPARK, true);
    kso_draw_text_centered(c, 35, 101, "RESERVE", true);

    for (unsigned i = 0u; i < 4u; i++) {
        int cx = 12 + (int)i * 14;
        bool on = (s->locks & LOCK_BITS[i]) != 0u;
        kso_rect(c, cx - 3, 110, 7, 5, true);
        if (on) {
            int level = fade_level(age, (uint32_t)i * 100u, 100u);
            for (int py = 0; py < 3; py++) {
                for (int px = 0; px < 5; px++) {
                    dither_px(c, cx - 2 + px, 111 + py, level);
                }
            }
        }
        kso_draw_text_centered(c, cx, 118, LOCK_LABELS[i], true);
    }
}

static void draw_wpm(kso_canvas_t *c, int y, uint8_t wpm) {
    char text[8] = {'W', 'P', 'M', ' ', '0', '0', '0', '\0'};
    text[4] = (char)('0' + (wpm / 100u) % 10u);
    text[5] = (char)('0' + (wpm / 10u) % 10u);
    text[6] = (char)('0' + wpm % 10u);
    kso_draw_text_centered(c, 32, y, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = team_press_age(s);

    kso_draw_text_centered(c, 32, 2, "TEAM", true);
    kso_draw_text_centered(c, 32, 11, "ASSEMBLY", true);
    kso_hline(c, 2, 20, 60, true);

    for (unsigned i = 0u; i < TEAM_COUNT; i++) {
        int x = (int)i * TEAM_W;
        bool active = (s->mods & TEAM_HEROES[i].mod_bit) != 0u;
        /* Stagger: each hero's fill powers up 100 ms after the previous
         * (cap 300 ms) on an ease-out Bayer ramp. Anticipation: active
         * figures dip 1 px for the first 100 ms after a press. */
        int fill_level = 16;
        if (active && age != UINT32_MAX) {
            fill_level = fade_level(age, (uint32_t)i * 100u, 200u);
        }
        int dip = (active && age < 100u) ? 1 : 0;
        draw_emblem_pip(c, x, 23 + dip, i, active);
        draw_hero(c, x, FIGURE_Y + dip, i, &TEAM_HEROES[i], active, fill_level);
        kso_draw_text_centered(c, x + TEAM_W / 2, 88, TEAM_LETTERS[i], true);
    }

    kso_hline(c, 0, 85, KSO_WIDTH, true);
    draw_reserve(c, s, age);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *layer_name = s->layer_name[0] != '\0' ? s->layer_name : "BASE";
    uint32_t age = team_press_age(s);

    kso_draw_text_centered(c, 32, 2, "ROSTER", true);
    kso_draw_text_centered(c, 32, 11, "ASSEMBLY", true);
    kso_hline(c, 2, 20, 60, true);

    for (unsigned i = 0u; i < TEAM_COUNT; i++) {
        int y = 24 + (int)i * 15;
        bool active = (s->mods & TEAM_HEROES[i].mod_bit) != 0u;
        kso_draw_text(c, 3, y, TEAM_HEROES[i].label, true);
        kso_draw_text_centered(c, 46, y, active ? "ON" : "OFF", true);
        kso_rect(c, 58, y + 1, 5, 5, true);
        if (active) {
            /* Follow-through: the state pip Bayer-fades in one frame after
             * its row's 100 ms stagger slot. */
            int level = fade_level(age, 100u + (uint32_t)i * 100u, 100u);
            for (int py = 0; py < 3; py++) {
                for (int px = 0; px < 3; px++) {
                    dither_px(c, 59 + px, y + 2 + py, level);
                }
            }
        }
        kso_hline(c, 2, y + 11, 60, true);
    }

    kso_draw_text(c, 3, 86, "RESERVE", true);
    for (unsigned i = 0u; i < 4u; i++) {
        int x = 47 + (int)i * 4;
        kso_rect(c, x, 86, 3, 5, true);
        if ((s->locks & LOCK_BITS[i]) != 0u) {
            int level = fade_level(age, 100u + (uint32_t)i * 100u, 100u);
            for (int py = 0; py < 3; py++) {
                dither_px(c, x + 1, 87 + py, level);
            }
        }
    }

    kso_hline(c, 2, 95, 60, true);
    draw_wpm(c, 100, s->wpm);
    kso_draw_text_centered(c, 32, 110, "LAYER", true);
    kso_draw_marquee_centered(c, 2, 60, 120, layer_name, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}

