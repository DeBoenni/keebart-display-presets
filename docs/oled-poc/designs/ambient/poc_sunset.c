// Animation: balanced
/*
 * PoC 210 — "Sunset & Power Lines" (OLED 64x128, Sofle Choc Pro).
 *
 * Anime silhouette scene: a banded sun sinking behind the ground line, a
 * telephone pole with catenary wires (integer parabolas) and two-frame
 * birds drifting across the sky. wpm acts as the wind: birds fly faster
 * while you type.
 *
 * Left:  banded sun sinking over the ground, pole silhouette on the
 *        right with 3 sagging wires, 2 drifting birds, layer name.
 * Right: sun cropped at the right screen edge, diagonal wires from a pole
 *        at the left, WPM readout sitting on the ground line, faster birds.
 */
#include "oled_canvas.h"

#define SUN_R 14
#define GROUND_Y 100

/* Sun centre height: triangle wave, sinks and rises over ~40 s. */
static int sun_cy(uint32_t now_ms) {
    uint32_t t = (now_ms / 250u) % 160u;
    int tri = (t < 80u) ? (int)t : (int)(160u - t);
    return 58 + tri / 2;                /* 58..98 */
}

/* Banded sun: filled circle with a horizontal gap every 4th row,
 * clipped at the ground line. */
static void banded_sun(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int y = cy + dy;
            if (dx * dx + dy * dy > r * r) continue;
            if (y >= GROUND_Y) continue;
            if (((unsigned)y % 4u) == 3u) continue;
            kso_px(c, cx + dx, y, true);
        }
    }
}

/* Two-frame bird at (bx, by): wings up / wings down. */
static void bird(kso_canvas_t *c, int bx, int by, bool wings_up) {
    if (wings_up) {
        kso_px(c, bx - 3, by + 1, true);
        kso_px(c, bx - 2, by,     true);
        kso_px(c, bx - 1, by - 1, true);
        kso_px(c, bx,     by,     true);
        kso_px(c, bx + 1, by - 1, true);
        kso_px(c, bx + 2, by,     true);
        kso_px(c, bx + 3, by + 1, true);
    } else {
        kso_px(c, bx - 3, by - 1, true);
        kso_px(c, bx - 2, by,     true);
        kso_px(c, bx - 1, by + 1, true);
        kso_px(c, bx,     by,     true);
        kso_px(c, bx + 1, by + 1, true);
        kso_px(c, bx + 2, by,     true);
        kso_px(c, bx + 3, by - 1, true);
    }
}

/* Wind from wpm: ms per pixel of drift, clamped 15..60. */
static int wind_ms(uint8_t wpm) {
    int spd = 60 - (int)wpm / 2;
    if (spd < 15) spd = 15;
    return spd;
}

/* Integer-parabola catenary wire from (px, y0) sagging to both edges. */
static void wire(kso_canvas_t *c, int px, int y0, int sag) {
    if (px < 8) px = 8;
    if (px > 55) px = 55;
    int l2 = px * px;
    int rspan = 63 - px;
    int r2 = rspan * rspan;
    for (int x = 0; x <= 63; x++) {
        int dx = (x < px) ? (px - x) : (x - px);
        int span2 = (x < px) ? l2 : r2;
        int y = y0 + (sag * dx * dx) / span2;
        kso_px(c, x, y, true);
    }
}

/* Telephone pole silhouette from top to bot. */
static void pole(kso_canvas_t *c, int px, int top, int bot) {
    kso_vline(c, px, top, bot - top + 1, true);
    kso_vline(c, px + 1, top + 6, bot - top - 5, true);
    kso_hline(c, px - 8, top + 4, 17, true);   /* crossarm */
    kso_px(c, px - 6, top + 3, true);           /* insulators */
    kso_px(c, px + 6, top + 3, true);
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void ground(kso_canvas_t *c) {
    kso_hline(c, 0, GROUND_Y, 64, true);
    kso_hline(c, 0, GROUND_Y + 2, 64, true);
    for (int x = 4; x < 64; x += 9) {
        kso_px(c, x, GROUND_Y - 1, true);
        kso_px(c, x + 1, GROUND_Y - 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cy = sun_cy(s->now_ms);
    int wind = wind_ms(s->wpm);

    kso_draw_text_centered(c, 32, 2, "SUNSET", true);
    banded_sun(c, 24, cy, SUN_R);

    pole(c, 46, 34, GROUND_Y);
    wire(c, 46, 40, 12);
    wire(c, 46, 45, 15);
    wire(c, 46, 50, 18);

    bool up = ((s->now_ms / 280u) & 1u) == 0u;
    int b1 = (int)((s->now_ms / (uint32_t)wind) % 84u) - 10;
    int b2 = (int)(((s->now_ms / (uint32_t)wind) + 40u) % 84u) - 10;
    bird(c, b1, 24, up);
    bird(c, b2, 38, !up);

    ground(c);

    char buf[11];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 10; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, 110, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cy = sun_cy(s->now_ms);
    int wind = wind_ms(s->wpm);

    banded_sun(c, 72, cy, 16);          /* cropped at the right edge */

    /* diagonal wires off the pole at the left */
    pole(c, 10, 44, GROUND_Y);
    kso_line(c, 10, 48, 66, 70, true);
    kso_line(c, 10, 52, 66, 80, true);
    kso_line(c, 10, 56, 66, 90, true);

    /* birds; wind = wpm */
    bool up = ((s->now_ms / 200u) & 1u) == 0u;
    int b = (int)((s->now_ms / (uint32_t)wind) % 80u) - 8;
    bird(c, b, 24, up);
    bird(c, 60 - b, 36, !up);

    /* ground line with the WPM readout sitting on it */
    kso_hline(c, 0, GROUND_Y, 64, true);
    kso_draw_text(c, 2, GROUND_Y - 8, "WPM", true);
    draw_wpm3(c, 26, GROUND_Y - 8, s->wpm);
    for (int x = 3; x < 64; x += 8) kso_px(c, x, GROUND_Y + 2, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
