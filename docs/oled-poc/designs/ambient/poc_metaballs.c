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
 */
#include "oled_canvas.h"

/* 4x4 ordered-dither thresholds (Bayer), 0..15, row-major. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5,
};

/* Metaball field over the whole canvas. fast=1 halves the phase
 * denominators, so the blobs slosh twice as fast. kso_px clips the edges. */
static void draw_blobs(kso_canvas_t *c, uint32_t now_ms, int fast) {
    int bx[3], by[3], r2[3];
    uint32_t phx = fast ? 350u : 700u;   /* ms per x phase step */
    uint32_t phy = fast ? 550u : 1100u;  /* ms per y phase step */
    uint32_t phr = fast ? 250u : 500u;   /* ms per radius phase step */
    for (int j = 0; j < 3; j++) {
        bx[j] = 32 + kso_sin32(now_ms / phx + (uint32_t)(j * 10)) * 22 / 127;
        by[j] = 64 + kso_sin32(now_ms / phy + (uint32_t)(j * 21)) * 48 / 127;
        int r = 11 + kso_sin32(now_ms / phr + (uint32_t)(j * 5)) * 3 / 127;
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

    /* Lava-level bar: the molten level sloshes back and forth. */
    kso_fill_rect(c, 4, 105, 56, 11, false); /* wax passes behind the glass */
    kso_rect(c, 3, 104, 58, 13, true);
    int w = 26 + kso_sin32(s->now_ms / 900u) * 20 / 127;
    if (w < 2) w = 2;
    if (w > 52) w = 52;
    kso_fill_rect(c, 5, 106, w, 9, true);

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
    kso_fill_rect(c, 58, 99 - fh, 3, fh, true); /* mercury column */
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
