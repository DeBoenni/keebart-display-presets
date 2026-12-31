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
 */
#include "oled_canvas.h"

/* Beam phase 0..31 for this frame; wpm shortens the turn period. */
static uint32_t beam_phase(const kso_state_t *s) {
    int w = s->wpm;
    if (w > 80) w = 80;
    uint32_t per = 2600u - (uint32_t)w * 20u;          /* 1000..2600 ms/turn */
    uint32_t step = per / 32u;                          /* >= 31, never 0 */
    return (s->now_ms / step) % 32u;
}

/* Tower half-width at row y (base y=104, top y=40). */
static int tower_hw(int y) {
    int t = 104 - y;
    if (t < 0) t = 0;
    if (t > 64) t = 64;
    return 8 - (t * 3) / 64;
}

/* Twinkling star field in the top y_max rows. */
static void star_field(kso_canvas_t *c, uint32_t now_ms, int count, int y_max,
                       uint32_t seed) {
    int span = y_max > 1 ? y_max : 1;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed;
        int x = 2 + (int)((n >> 24) % 60u);
        int y = 2 + (int)((n >> 16) % (uint32_t)span);
        if (((now_ms / 200u + (uint32_t)i * 7u) % 4u) != 0u) kso_px(c, x, y, true);
    }
}

/* Dotted beam ray from (lx, ly) along 32-step angle ang, both ways. */
static void beam(kso_canvas_t *c, int lx, int ly, uint32_t ang) {
    for (int d = 0; d < 2; d++) {
        uint32_t a = ang + (uint32_t)d * 16u;
        int dx = kso_sin32(a + 8u);                    /* cos */
        int dy = kso_sin32(a);                         /* sin */
        for (int t = 10; t <= 36; t += 3) {
            kso_px(c, lx + (dx * t) / 127, ly + (dy * t) / 127, true);
        }
    }
}

/* Recent press within this window (wrap-safe subtraction). */
static int press_recent(const kso_state_t *s, uint32_t window) {
    return s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
           (s->now_ms - s->last_press_ms) < window;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t a = beam_phase(s);
    int lx = 32, ly = 34;

    star_field(c, now, 8, 38, 55u);

    /* rotating dotted beam, drawn first so the tower/lamp sit on top */
    beam(c, lx, ly, a);

    /* lamp flare on a recent press */
    if (press_recent(s, 600u)) {
        kso_fill_circle(c, lx, ly, 5, true);
        for (int t = 4; t <= 12; t += 2) {
            int dx = (kso_sin32(a + 8u) * t) / 127;
            int dy = (kso_sin32(a) * t) / 127;
            kso_px(c, lx + dx, ly + dy, true);
            kso_px(c, lx - dx, ly - dy, true);
        }
    }

    /* lamp room + roof */
    kso_rect(c, 25, 30, 14, 8, true);
    kso_fill_rect(c, 27, 32, 10, 4, true);              /* lit glass */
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

    star_field(c, now, 6, 56, 913u);

    /* sea horizon */
    kso_hline(c, 0, 64, 64, true);

    /* two wave sine lines drifting */
    for (int x = 0; x < 64; x++) {
        int y1 = 76 + (kso_sin32(now / 300u + (uint32_t)x * 2u) * 3) / 127;
        int y2 = 88 + (kso_sin32(now / 430u + (uint32_t)x * 3u + 9u) * 4) / 127;
        kso_px(c, x, y1, true);
        kso_px(c, x, y2, true);
    }

    /* ship crossing the horizon, speed from wpm */
    int w = s->wpm;
    if (w > 60) w = 60;
    uint32_t sd = 200u - (uint32_t)w;                   /* >= 140, never 0 */
    int sx = (int)((now / sd) % 92u) - 14;
    kso_line(c, sx, 60, sx + 12, 60, true);            /* hull top */
    kso_line(c, sx, 60, sx + 2, 64, true);
    kso_line(c, sx + 12, 60, sx + 10, 64, true);
    kso_hline(c, sx + 2, 64, 9, true);                 /* hull bottom */
    kso_vline(c, sx + 6, 50, 10, true);                /* mast */
    kso_line(c, sx + 6, 50, sx + 12, 58, true);        /* sail */
    kso_hline(c, sx + 6, 58, 7, true);
    kso_px(c, sx + 6, 48, true);                        /* flag */
    kso_px(c, sx + 7, 49, true);

    /* dashed reflection column under the beam; width follows beam angle */
    int sdy = kso_sin32(a);
    if (sdy < 0) sdy = -sdy;
    int bw = 1 + sdy / 64;                              /* 1..2 */
    int wide = sdy > 100 ? 1 : 0;                      /* beam near vertical */
    uint32_t dash = now / 50u;
    for (int y = 66; y <= 122; y++) {
        if (((uint32_t)y + dash) % 7u < 3u + (uint32_t)wide) {
            kso_hline(c, 32 - bw, y, 2 * bw + 1, true);
        }
    }

    /* lamp flare on a recent press: solid flash near the horizon */
    if (press_recent(s, 600u)) {
        for (int y = 66; y <= 84; y++) {
            kso_hline(c, 32 - bw - 1, y, 2 * bw + 3, true);
        }
        kso_px(c, 28, 64, true);
        kso_px(c, 36, 64, true);
        kso_px(c, 32, 60, true);
        kso_px(c, 32, 68, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
