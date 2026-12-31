// Animation: always
/*
 * PoC 7 — "DVD Screensaver" (OLED 64x128, Sofle Choc Pro).
 *
 * The classic bouncing DVD logo, fully deterministic from now_ms. Each axis
 * is a triangle wave with an integer milli-pixel speed chosen so wall bounces
 * land on whole milliseconds; the combined pattern repeats every SUPER ms, so
 * all position math is done modulo the super period (bounded, no overflow).
 * Every wall hit flips the logo between outline and inverted, and corner hits
 * (both axes bouncing in the same instant) are counted with a closed-form
 * division by lcm(bounce intervals) — no simulation loop needed.
 *
 * Left:  1x speed logo in a full-height arena, corner counter in the header.
 *        x bounce every 1300 ms, y every 1700 ms, super period 44200 ms,
 *        corner every 22100 ms.
 * Right: 2x speed logo with a short ghost trail; x bounce every 650 ms,
 *        y every 1150 ms, super period 29900 ms, corner every 14950 ms;
 *        bounce counter + WPM in the footer.
 */
#include "oled_canvas.h"

#define LOGO_W 21
#define LOGO_H 12

/* left half (1x): arena rect (1,10,62,116) -> inner 60x114 px */
#define L_SPAN_X_MP 39000u     /* (60-21) px * 1000 */
#define L_SPAN_Y_MP 102000u    /* (114-12) px * 1000 */
#define L_VX 30u               /* milli-px per ms -> bounce every 1300 ms */
#define L_VY 60u               /* milli-px per ms -> bounce every 1700 ms */
#define L_IV_X 1300u
#define L_IV_Y 1700u
#define L_SUPER 44200u         /* lcm(2*1300, 2*1700) */
#define L_CORNER_IV 22100u     /* lcm(1300, 1700) */

/* right half (2x): arena rect (1,10,62,106) -> inner 60x104 px */
#define R_SPAN_X_MP 39000u
#define R_SPAN_Y_MP 92000u     /* (104-12) px * 1000 */
#define R_VX 60u               /* bounce every 650 ms */
#define R_VY 80u               /* bounce every 1150 ms */
#define R_IV_X 650u
#define R_IV_Y 1150u
#define R_SUPER 29900u         /* lcm(1300, 2300) */
#define R_CORNER_IV 14950u    /* lcm(650, 1150) */

/* Triangle wave: position in px within [0, span], from time t (ms). */
static int tri_pos(uint32_t t, uint32_t v_mp, uint32_t span_mp) {
    uint32_t m = (t * v_mp) % (2u * span_mp);
    uint32_t p = (m <= span_mp) ? m : 2u * span_mp - m;
    return (int)(p / 1000u);
}

static void draw_logo(kso_canvas_t *c, int x, int y, bool inverted) {
    kso_rect(c, x, y, LOGO_W, LOGO_H, true);
    if (inverted) {
        kso_fill_rect(c, x + 1, y + 1, LOGO_W - 2, LOGO_H - 2, true);
        kso_draw_text(c, x + 2, y + 3, "DVD", false);
    } else {
        kso_draw_text(c, x + 2, y + 3, "DVD", true);
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % L_SUPER;
    int x = 2 + tri_pos(t, L_VX, L_SPAN_X_MP);
    int y = 11 + tri_pos(t, L_VY, L_SPAN_Y_MP);
    /* flip style on every wall hit; per super period the hit count is even,
       so the parity stays consistent across periods */
    bool inv = (((s->now_ms / L_IV_X) + (s->now_ms / L_IV_Y)) & 1u) != 0u;

    kso_draw_text(c, 2, 1, "DVD", true);
    kso_draw_text(c, 32, 1, "C", true);
    draw_u32(c, 38, 1, (s->now_ms / L_CORNER_IV) % 10000u);

    kso_rect(c, 1, 10, 62, 116, true);
    draw_logo(c, x, y, inv);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms % R_SUPER;
    int x = 2 + tri_pos(t, R_VX, R_SPAN_X_MP);
    int y = 11 + tri_pos(t, R_VY, R_SPAN_Y_MP);
    bool inv = (((s->now_ms / R_IV_X) + (s->now_ms / R_IV_Y)) & 1u) != 0u;

    /* short ghost trail: logo position a few hundred ms in the past */
    for (int k = 3; k >= 1; k--) {
        uint32_t past = (t + R_SUPER - (uint32_t)k * 220u) % R_SUPER;
        int gx = 2 + tri_pos(past, R_VX, R_SPAN_X_MP);
        int gy = 11 + tri_pos(past, R_VY, R_SPAN_Y_MP);
        kso_fill_rect(c, gx, gy, 3, 3, true);
    }

    kso_draw_text(c, 2, 1, "2X", true);
    kso_draw_text(c, 32, 1, "C", true);
    draw_u32(c, 38, 1, (s->now_ms / R_CORNER_IV) % 10000u);

    kso_rect(c, 1, 10, 62, 106, true);
    draw_logo(c, x, y, inv);

    /* footer: total wall bounces + WPM */
    kso_draw_text(c, 2, 119, "B", true);
    draw_u32(c, 8, 119, ((s->now_ms / R_IV_X) + (s->now_ms / R_IV_Y)) % 10000u);
    kso_draw_text(c, 34, 119, "W", true);
    draw_u32(c, 40, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
