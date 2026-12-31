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
 */
#include "oled_canvas.h"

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t k = 2u + (s->now_ms / 1200u) % 6u;
    uint32_t rot = (s->now_ms / 60u) % 360u;
    int px, py;
    rose_pt(k, rot, 0u, &px, &py);
    for (uint32_t d = 2u; d <= 720u; d += 2u) {
        int x, y;
        rose_pt(k, rot, d, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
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
    uint32_t k = 2u + (s->now_ms / 1200u) % 6u;
    uint32_t rot = (s->now_ms / 60u) % 360u;
    const int rings[5] = { 6, 12, 18, 24, 30 };
    for (int ri = 0; ri < 5; ri++) {
        int rr = rings[ri];
        for (uint32_t d = 0u; d < 360u; d += 5u) {
            kso_px(c, 32 + rr * cos_d(d) / 127, 62 + rr * sin_d(d) / 127, true);
        }
    }
    /* rose as sparse dots */
    for (uint32_t d = 0u; d < 360u; d += 8u) {
        int x, y;
        rose_pt(k, rot, d, &x, &y);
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
