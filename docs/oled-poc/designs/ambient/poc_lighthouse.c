// Animation: balanced
/*
 * PoC 203 — "Lighthouse" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. wpm sets the
 * rotation speed of the lamp beam; a recent key press flares the lamp.
 *
 * Left:  cliff, striped tapered tower, lamp room; a dotted beam rotates
 *        around the lamp (both directions), flaring on a recent press.
 * Right: sea horizon with twinkling stars, two sine wave lines, a ship
 *        crossing, and the beam's dashed reflection column on the water —
 *        solid flash near the horizon on a recent press.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms and the beam angle advances once per 100 ms frame.
 *   HERO    — the lamp flare: automatic every 6000 ms (100 ms anticipation
 *             where the lamp dims, 200 ms ease-out attack, 500 ms dithered
 *             decay) and re-triggered by a keypress, whose 600 ms flare
 *             decays on an ease-out curve through Bayer dither instead of
 *             popping off (follow-through).
 *   SUPPORT — the beam rotates on a quantized turn period (continuous loop,
 *             linear angle is correct) with dots that Bayer-fade with
 *             distance from the lamp; the ship crosses on a quantized loop
 *             with a gentle sine bob (organic arc).
 *   TEXTURE — stars twinkle through Bayer density (was binary blink); the
 *             wave lines drift on quantized 300/400 ms sines; the reflection
 *             dashes scroll on a 100 ms beat.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define LH_CYCLE 6000u   /* automatic flare beat */

/* Beam phase 0..31 for this frame; wpm shortens the turn period.
 * The period is rounded to 100 ms and the angle advances in whole frames. */
static uint32_t beam_phase(const kso_state_t *s) {
    int w = s->wpm;
    if (w > 80) w = 80;
    uint32_t per = 2600u - (uint32_t)w * 20u;          /* 1000..2600 ms/turn */
    per = (per / 100u) * 100u;                          /* quantized */
    uint32_t frames = per / 100u;                       /* 10..26, never 0 */
    return ((s->now_ms / 100u) * 32u / frames) % 32u;
}

/* Flare level 0..16: automatic beat every 6000 ms (100 ms anticipation dim,
 * 200 ms ease-out attack, 500 ms decay) plus a 600 ms ease-out decay after
 * a keypress; the stronger of the two wins. */
static int flare_level(const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int level = 0;
    uint32_t cyc = now % LH_CYCLE;
    if (cyc < 100u) {
        level = 4;                                     /* anticipation dim */
    } else if (cyc < 300u) {
        level = ease_out((int)((cyc - 100u) * 256u / 200u)) * 16 / 256;
    } else if (cyc < 800u) {
        level = 16 - (int)((cyc - 300u) * 16u / 500u);
    }
    if (s->last_press_ms != 0u && now >= s->last_press_ms) {
        uint32_t p = now - s->last_press_ms;
        if (p < 600u) {
            int pl = 16 - (int)(p * 16u / 600u);
            if (pl > level) level = pl;
        }
    }
    return level;
}

/* Tower half-width at row y (base y=104, top y=40). */
static int tower_hw(int y) {
    int t = 104 - y;
    if (t < 0) t = 0;
    if (t > 64) t = 64;
    return 8 - (t * 3) / 64;
}

/* Twinkling star field in the top y_max rows (TEXTURE): Bayer density
 * twinkle on a quantized 200 ms beat (was binary on/off). */
static void star_field(kso_canvas_t *c, uint32_t now_ms, int count, int y_max,
                       uint32_t seed) {
    int span = y_max > 1 ? y_max : 1;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed;
        int x = 2 + (int)((n >> 24) % 60u);
        int y = 2 + (int)((n >> 16) % (uint32_t)span);
        uint32_t ph = (now_ms / 200u + (uint32_t)i * 7u) % 4u;
        px_dither(c, x, y, ph == 0u ? 5 : 16);
    }
}

/* Dotted beam ray from (lx, ly) along 32-step angle ang, both ways; dots
 * Bayer-fade with distance from the lamp. */
static void beam(kso_canvas_t *c, int lx, int ly, uint32_t ang) {
    for (int d = 0; d < 2; d++) {
        uint32_t a = ang + (uint32_t)d * 16u;
        int dx = kso_sin32(a + 8u);                    /* cos */
        int dy = kso_sin32(a);                         /* sin */
        for (int t = 10; t <= 36; t += 3) {
            int level = 16 - (t - 10) * 12 / 26;
            px_dither(c, lx + (dx * t) / 127, ly + (dy * t) / 127, level);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t a = beam_phase(s);
    int lx = 32, ly = 34;
    int flare = flare_level(s);

    star_field(c, now, 8, 38, 55u);

    /* rotating dotted beam, drawn first so the tower/lamp sit on top */
    beam(c, lx, ly, a);

    /* lamp flare: dithered disc + rays that fade on the ease-out decay */
    if (flare > 0) {
        for (int dy = -5; dy <= 5; dy++) {
            for (int dx = -5; dx <= 5; dx++) {
                if (dx * dx + dy * dy <= 25) px_dither(c, lx + dx, ly + dy, flare);
            }
        }
        for (int t = 4; t <= 12; t += 2) {
            int dx = (kso_sin32(a + 8u) * t) / 127;
            int dy = (kso_sin32(a) * t) / 127;
            px_dither(c, lx + dx, ly + dy, flare);
            px_dither(c, lx - dx, ly - dy, flare);
        }
    }

    /* lamp room + roof; the glass dims during the anticipation frame */
    kso_rect(c, 25, 30, 14, 8, true);
    if (flare == 4) {
        for (int y = 32; y < 36; y++) {
            for (int x = 27; x < 37; x++) px_dither(c, x, y, 6);
        }
    } else {
        kso_fill_rect(c, 27, 32, 10, 4, true);              /* lit glass */
    }
    kso_line(c, 25, 30, 32, 24, true);
    kso_line(c, 39, 30, 32, 24, true);
    kso_px(c, 32, 23, true);

    /* tapered tower with alternating stripes (erased bands) */
    for (int y = 40; y <= 104; y++) {
        int hw = tower_hw(y);
        int stripe = (((104 - y) / 8) % 2) == 1;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, !stripe);
    }
    kso_fill_rect(c, 30, 92, 5, 12, false);             /* door */

    /* cliff along the bottom, jagged top edge */
    for (int x = 0; x < 64; x++) {
        int ty = 106 + (int)(((uint32_t)x * 2654435761u >> 24) % 6u);
        kso_vline(c, x, ty, 128 - ty, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t a = beam_phase(s);
    int flare = flare_level(s);

    star_field(c, now, 6, 56, 913u);

    /* sea horizon */
    kso_hline(c, 0, 64, 64, true);

    /* two wave sine lines drifting on quantized 300/400 ms sines */
    for (int x = 0; x < 64; x++) {
        int y1 = 76 + (kso_sin32(now / 300u + (uint32_t)x * 2u) * 3) / 127;
        int y2 = 88 + (kso_sin32(now / 400u + (uint32_t)x * 3u + 9u) * 4) / 127;
        kso_px(c, x, y1, true);
        kso_px(c, x, y2, true);
    }

    /* ship crossing the horizon on a quantized loop, bobbing on a sine */
    int w = s->wpm;
    if (w > 60) w = 60;
    uint32_t sd = w >= 30 ? 100u : 200u;
    int sx = (int)((now / sd) % 92u) - 14;
    int bob = kso_sin32(now / 200u) / 85;               /* +-1 px */
    int sy = 60 + bob;
    kso_line(c, sx, sy, sx + 12, sy, true);             /* hull top */
    kso_line(c, sx, sy, sx + 2, sy + 4, true);
    kso_line(c, sx + 12, sy, sx + 10, sy + 4, true);
    kso_hline(c, sx + 2, sy + 4, 9, true);              /* hull bottom */
    kso_vline(c, sx + 6, sy - 10, 10, true);            /* mast */
    kso_line(c, sx + 6, sy - 10, sx + 12, sy - 2, true); /* sail */
    kso_hline(c, sx + 6, sy - 2, 7, true);
    kso_px(c, sx + 6, sy - 12, true);                   /* flag */
    kso_px(c, sx + 7, sy - 11, true);

    /* dashed reflection column under the beam; width follows beam angle */
    int sdy = kso_sin32(a);
    if (sdy < 0) sdy = -sdy;
    int bw = 1 + sdy / 64;                              /* 1..2 */
    int wide = sdy > 100 ? 1 : 0;                       /* beam near vertical */
    uint32_t dash = now / 100u;
    for (int y = 66; y <= 122; y++) {
        if (((uint32_t)y + dash) % 7u < 3u + (uint32_t)wide) {
            kso_hline(c, 32 - bw, y, 2 * bw + 1, true);
        }
    }

    /* lamp flare on the water: dithered flash near the horizon that fades
     * on the same ease-out decay as the lamp itself */
    if (flare > 4) {
        for (int y = 66; y <= 84; y++) {
            for (int x = 32 - bw - 1; x <= 32 + bw + 1; x++) {
                px_dither(c, x, y, flare);
            }
        }
        px_dither(c, 28, 64, flare);
        px_dither(c, 36, 64, flare);
        px_dither(c, 32, 60, flare);
        px_dither(c, 32, 68, flare);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
