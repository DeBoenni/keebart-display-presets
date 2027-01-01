// Animation: always
/*
 * PoC 54 — "Rose" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. Rhodonea rose r = cos(k*theta) with k cycling 2..7 so the
 * petal count morphs (k odd -> k petals, k even -> 2k petals); k steps every
 * 1.2 s and the whole rose spins with now_ms.
 *
 * Left:  the morphing rose as a connected polar polyline over two turns.
 * Right: polar rings (concentric circles) with the rose drawn as sparse
 *        dots, plus the current k and the petal-count readout.
 *
 * Motion: spin quantized to 100ms frames (2 deg/frame). Hero: the morph —
 * in the 100ms before each k step the rose contracts 10% (anticipation),
 * then re-blooms to full size on an ease-out curve over 300ms
 * (kmo_ease_out) as the new petal count appears. Support: a Bayer-dithered
 * ghost of the rose from 100ms ago (level 6) trails the spin
 * (follow-through). Texture: the right-panel polar rings fade outward via
 * Bayer dither (level 16-2 per ring), a radiating stagger from the centre.
 * All timings are multiples of 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

static int sin_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg));
}

static int cos_d(uint32_t deg) {
    return kso_sin32(ph_deg(deg + 90u));
}

/* Rose point: r = 24*cos(k*d - rot), then polar to screen (negative r flips). */
static void rose_pt(uint32_t k, uint32_t rot, uint32_t d, int *x, int *y) {
    int r = 24 * cos_d(k * d + 720u - rot) / 127;    /* -24..24 */
    *x = 32 + r * cos_d(d) / 127;
    *y = 62 + r * sin_d(d) / 127;
}

/* Morph scale (per-mille): contract to 900 in the 100ms before each k step
 * (anticipation), then re-bloom to 1000 eased over 300ms. */
static int rose_scale(uint32_t now) {
    uint32_t seg = now % 1200u;
    if (seg >= 1100u) return 900;
    if (seg < 300u) return 900 + (int)kmo_ease_out(seg, 300u) * 100 / 1000;
    return 1000;
}

/* Scale a rose point toward the centre (32, 62) by per-mille `scale`. */
static void rose_scale_pt(int *x, int *y, int scale) {
    *x = 32 + (*x - 32) * scale / 1000;
    *y = 62 + (*y - 62) * scale / 1000;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t k = 2u + (now / 1200u) % 6u;
    uint32_t rot = ((now / 100u) * 2u) % 360u;
    uint32_t rot_lag = ((lag / 100u) * 2u) % 360u;
    int scale = rose_scale(now);
    int px, py;
    rose_pt(k, rot, 0u, &px, &py);
    rose_scale_pt(&px, &py, scale);
    for (uint32_t d = 2u; d <= 720u; d += 2u) {
        int x, y;
        rose_pt(k, rot, d, &x, &y);
        rose_scale_pt(&x, &y, scale);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    /* Follow-through: dithered ghost rose one frame behind the spin. */
    int gx, gy;
    rose_pt(k, rot_lag, 0u, &gx, &gy);
    rose_scale_pt(&gx, &gy, scale);
    for (uint32_t d = 4u; d <= 720u; d += 4u) {
        int x, y;
        rose_pt(k, rot_lag, d, &x, &y);
        rose_scale_pt(&x, &y, scale);
        kmo_line_d(c, gx, gy, x, y, 6);
        gx = x;
        gy = y;
    }
    kso_fill_circle(c, 32, 62, 1, true);
    char kb[4];
    kb[0] = 'k';
    kb[1] = '=';
    kb[2] = (char)('0' + k);
    kb[3] = '\0';
    kso_draw_text_centered(c, 32, 4, kb, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    uint32_t k = 2u + (now / 1200u) % 6u;
    uint32_t rot = ((now / 100u) * 2u) % 360u;
    uint32_t rot_lag = ((lag / 100u) * 2u) % 360u;
    int scale = rose_scale(now);
    /* Texture: polar rings fade outward via Bayer dither (radiating
     * stagger from the centre: level 16, 14, 12, 10, 8). */
    const int rings[5] = { 6, 12, 18, 24, 30 };
    for (int ri = 0; ri < 5; ri++) {
        int rr = rings[ri];
        int level = 16 - ri * 2;
        for (uint32_t d = 0u; d < 360u; d += 5u) {
            kmo_dither_px(c, 32 + rr * cos_d(d) / 127, 62 + rr * sin_d(d) / 127, level);
        }
    }
    /* Follow-through: dithered ghost dots one frame behind. */
    for (uint32_t d = 0u; d < 360u; d += 8u) {
        int x, y;
        rose_pt(k, rot_lag, d, &x, &y);
        rose_scale_pt(&x, &y, scale);
        kmo_dither_px(c, x, y, 6);
    }
    /* rose as sparse dots (hero) */
    for (uint32_t d = 0u; d < 360u; d += 8u) {
        int x, y;
        rose_pt(k, rot, d, &x, &y);
        rose_scale_pt(&x, &y, scale);
        kso_px(c, x, y, true);
    }
    uint32_t pet = (k & 1u) ? k : 2u * k;      /* petal count */
    char kb[4];
    kb[0] = 'k';
    kb[1] = '=';
    kb[2] = (char)('0' + k);
    kb[3] = '\0';
    kso_draw_text_centered(c, 32, 108, kb, true);
    char pb[4];
    pb[0] = 'P';
    pb[1] = (char)('0' + pet / 10u);
    pb[2] = (char)('0' + pet % 10u);
    pb[3] = '\0';
    kso_draw_text_centered(c, 32, 116, pb, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
