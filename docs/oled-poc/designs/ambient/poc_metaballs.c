// Animation: always
/*
 * PoC — "Metaball Lava Lamp" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the lamp never parks; every pixel derives from now_ms alone,
 * so a frame is a pure function of (state, now_ms) and the renderer keeps no
 * memory between calls.
 *
 * Three metaballs ride Lissajous paths (bx, by and radius all come from
 * kso_sin32). Each pixel takes the smallest (d2 - r*r) across the blobs:
 * negative means inside a core (solid), 0..7 is the rim band, softened with
 * a 4x4 ordered (Bayer) dither that goes sparser away from the core.
 * Integer math only: no square root, no division in the field loop.
 *
 * Left:  blobs + inverted LAVA badge + sloshing lava-level bar + layer name.
 * Right: blobs (phase denominators halve above 60 wpm, so brisk typing heats
 *        the lamp) + WPM thermometer on the right edge + WPM digits.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms.
 *   HERO    — a surge every 6000 ms: one blob (rotating) crouches for 100 ms
 *             (anticipation, radius -2 px), swells +4 px on a 500 ms ease-out,
 *             holds 300 ms, then settles on a 400 ms ease-in-out.
 *   SUPPORT — the other two blobs follow the hero 100 ms apart (stagger and
 *             follow-through); the Lissajous drift stays sinusoidal, which is
 *             naturally eased — never linear.
 *   TEXTURE — the rim band keeps its 4x4 Bayer dither; the lava-level bar and
 *             the WPM thermometer get Bayer-dithered leading edges (meniscus)
 *             instead of hard binary cuts.
 */
#include "oled_canvas.h"

/* 4x4 ordered-dither thresholds (Bayer), 0..15, row-major. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5,
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define MB_CYCLE 6000u

/* Surge envelope in px; e = ms since this blob's surge start.
 * [0,100) anticipation -2, [100,600) ease-out expand -2 -> +4,
 * [600,900) hold +4, [900,1300) ease-in-out settle -> 0, else rest. */
static int surge_offset(uint32_t e) {
    if (e < 100u) return -2;                       /* anticipation frame */
    if (e < 600u) {                                /* hero expand, ease-out */
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -2 + (6 * t) / 256;
    }
    if (e < 900u) return 4;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {                               /* settle, ease-in-out */
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 4 - (4 * t) / 256;
    }
    return 0;
}

/* Metaball field over the whole canvas. fast=1 halves the phase
 * denominators, so the blobs slosh twice as fast. kso_px clips the edges. */
static void draw_blobs(kso_canvas_t *c, uint32_t now_ms, int fast) {
    int bx[3], by[3], r2[3];
    uint32_t phx = fast ? 300u : 600u;   /* ms per x phase step (100 ms quantized) */
    uint32_t phy = fast ? 500u : 1000u;  /* ms per y phase step */
    uint32_t phr = fast ? 200u : 400u;   /* ms per radius phase step */
    uint32_t cyc = now_ms % MB_CYCLE;
    uint32_t hero = (now_ms / MB_CYCLE) % 3u;
    for (int j = 0; j < 3; j++) {
        /* stagger: each blob surges 100 ms after the previous (follow-through) */
        uint32_t delay = (uint32_t)((j + 3 - (int)hero) % 3) * 100u;
        uint32_t e = (cyc + MB_CYCLE - delay) % MB_CYCLE;
        int surge = surge_offset(e);
        bx[j] = 32 + kso_sin32(now_ms / phx + (uint32_t)(j * 10)) * 22 / 127;
        by[j] = 64 + kso_sin32(now_ms / phy + (uint32_t)(j * 21)) * 48 / 127;
        int r = 11 + kso_sin32(now_ms / phr + (uint32_t)(j * 5)) * 3 / 127 + surge;
        if (r < 4) r = 4;
        r2[j] = r * r;
    }
    for (int y = 0; y < (int)KSO_HEIGHT; y++) {
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int rim = 1000; /* smallest (d2 - r*r) across the three blobs */
            for (int j = 0; j < 3; j++) {
                int ddx = x - bx[j];
                int ddy = y - by[j];
                int d2 = ddx * ddx + ddy * ddy + 1;
                int t = d2 - r2[j];
                if (t < rim) rim = t;
            }
            if (rim < 0) {
                kso_px(c, x, y, true); /* inside a core: solid lava */
            } else if (rim < 8) {
                /* rim band: ordered dither, denser toward the core */
                int thr = (8 - rim) * 2;
                if (BAYER4[(y & 3) * 4 + (x & 3)] < thr) kso_px(c, x, y, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_blobs(c, s->now_ms, 0);

    /* LAVA badge: inverse text on a filled pill. */
    kso_fill_round_rect(c, 2, 2, 60, 12, 3, true);
    kso_draw_text_centered(c, 32, 4, "LAVA", false);

    /* Lava-level bar: the molten level sloshes back and forth (sinusoidal,
     * naturally eased) with a Bayer-dithered leading edge. */
    kso_fill_rect(c, 4, 105, 56, 11, false); /* wax passes behind the glass */
    kso_rect(c, 3, 104, 58, 13, true);
    int w = 26 + kso_sin32(s->now_ms / 900u) * 20 / 127;
    if (w < 2) w = 2;
    if (w > 52) w = 52;
    kso_fill_rect(c, 5, 106, w, 9, true);
    for (int y = 106; y < 115; y++) px_dither(c, 5 + w, y, 8);

    /* Layer name on a cleared footer band. */
    kso_fill_rect(c, 0, 118, (int)KSO_WIDTH, 10, false);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 120, lname, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Brisk typing heats the lamp: the blobs slosh twice as fast. */
    draw_blobs(c, s->now_ms, s->wpm > 60);

    /* WPM thermometer on the right edge, over a cleared lane. */
    kso_fill_rect(c, 54, 14, 10, 98, false);
    kso_rect(c, 57, 16, 5, 84, true); /* tube */
    for (int k = 1; k <= 3; k++) {
        int ty = 17 + 82 * k / 4;
        kso_hline(c, 55, ty, 2, true); /* quarter ticks */
    }
    int level = s->wpm > 120 ? 120 : (int)s->wpm;
    int fh = level * 82 / 120;
    if (fh > 0) {
        /* mercury column with a Bayer-dithered meniscus row on top */
        kso_fill_rect(c, 58, 99 - fh + 1, 3, fh - 1, true);
        for (int x = 58; x < 61; x++) px_dither(c, x, 99 - fh, 12);
    }
    kso_fill_rect(c, 58, 98, 3, 2, true);        /* neck into the bulb */
    kso_fill_circle(c, 59, 104, 5, true);        /* bulb */

    /* WPM digits on a cleared footer band. */
    kso_fill_rect(c, 0, 118, (int)KSO_WIDTH, 10, false);
    char n[8] = {'W', 'P', 'M', ' ', '?', '?', '?', '\0'};
    n[4] = (char)('0' + (s->wpm / 100u) % 10u);
    n[5] = (char)('0' + (s->wpm / 10u) % 10u);
    n[6] = (char)('0' + s->wpm % 10u);
    kso_draw_text_centered(c, 32, 120, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
