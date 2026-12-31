// Animation: always
/*
 * PoC 36 — "Jack-o-Lantern" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. The pumpkin body is painted filled and the face carved
 * back out; the candle flame radius follows a deterministic clock divider and
 * its halo toggles on another, so the flicker always moves between frames. The
 * bat flaps across the right sky and the marquee scrolls with now_ms.
 *
 * Left:  jack-o-lantern with carved triangle eyes, nose and jagged grin, a
 *        flickering candle on the stem, twinkling stars, ground, "OCT 31".
 * Right: full moon with craters, a flapping bat crossing the sky, and a
 *        scrolling "HAPPY HALLOWEEN!" marquee along the bottom.
 */
#include "oled_canvas.h"

static uint8_t hash8(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n ^= n >> 13;
    n *= 2246822519u;
    n ^= n >> 16;
    return (uint8_t)(n & 0xFFu);
}

/* Filled triangle, scanline; edges with dy==0 never divide. */
static void fill_tri(kso_canvas_t *c, int ax, int ay, int bx, int by,
                     int cx, int cy, bool on) {
    int ymin = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    int ymax = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    for (int y = ymin; y <= ymax; y++) {
        int xs[3];
        int n = 0;
        if ((y >= ay && y < by) || (y >= by && y < ay))
            xs[n++] = ax + (bx - ax) * (y - ay) / (by - ay);
        if ((y >= by && y < cy) || (y >= cy && y < by))
            xs[n++] = bx + (cx - bx) * (y - by) / (cy - by);
        if ((y >= cy && y < ay) || (y >= ay && y < cy))
            xs[n++] = cx + (ax - cx) * (y - cy) / (ay - cy);
        if (n >= 2) {
            int x0 = xs[0] < xs[1] ? xs[0] : xs[1];
            int x1 = xs[0] < xs[1] ? xs[1] : xs[0];
            kso_hline(c, x0, y, x1 - x0 + 1, on);
        }
    }
}

/* Thin ring outline, r=1 is a plus shape. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, on);
        }
    }
}

/* Bat silhouette at (x,y); wing tips lift on alternate flap frames. */
static void bat(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    int lift = ((now_ms / 110u) & 1u) != 0u ? 4 : 0;
    kso_fill_circle(c, x, y, 2, true);
    kso_px(c, x - 1, y - 3, true);                /* ears */
    kso_px(c, x + 1, y - 3, true);
    for (int k = 0; k <= 8; k++) {
        int top = y - 1 - (k * lift) / 8;
        int bot = y + 1 + ((k + 1) & 1);           /* scalloped lower edge */
        if (bot > top) {
            kso_vline(c, x - 2 - k, top, bot - top + 1, true);
            kso_vline(c, x + 2 + k, top, bot - top + 1, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* twinkling stars in the night sky */
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 1103515245u + 77u;
        int x = 2 + (int)((n >> 9) % 60u);
        int y = 2 + (int)((n >> 17) % 24u);
        if ((hash8(s->now_ms / 240u + (uint32_t)i) & 3u) != 0u) kso_px(c, x, y, true);
    }

    /* candle flame: radius on a clock divider, halo on another, x wobble */
    int fx = 32 + (kso_sin32(s->now_ms / 130u) * 1) / 127;
    int fy = 30;
    int fr = 1 + (int)((s->now_ms / 130u) % 3u);   /* 1..3, always flickers */
    if (((s->now_ms / 260u) & 1u) != 0u) ring(c, fx, fy, fr + 2, true);
    kso_fill_circle(c, fx, fy, fr, true);
    /* candle body and stem */
    kso_rect(c, 29, fy + 4, 7, 8, true);
    kso_fill_rect(c, 30, 46, 5, 7, true);

    /* pumpkin body, filled, then ridges and face carved back out */
    int cx = 32, cy = 74, r = 22;
    kso_fill_circle(c, cx, cy, r, true);
    for (int d = -16; d <= 16; d += 8) {
        for (int y = cy - r + 2; y <= cy + r - 2; y++) {
            int dy = y - cy;
            if (d * d + dy * dy < (r - 1) * (r - 1)) kso_px(c, cx + d, y, false);
        }
    }
    fill_tri(c, 20, 66, 29, 66, 24, 75, false);     /* left eye */
    fill_tri(c, 35, 66, 44, 66, 40, 75, false);     /* right eye */
    fill_tri(c, 29, 76, 35, 76, 32, 82, false);     /* nose */
    for (int x = 18; x <= 46; x++) {                /* jagged grin */
        int d = x - cx;
        int yt = 84 + (d * d) / 22;
        for (int y = yt; y <= yt + 3 && y < cy + r - 1; y++) {
            if ((x == 26 || x == 27 || x == 37 || x == 38) && y > yt + 1) continue;
            kso_px(c, x, y, false);
        }
    }
    ring(c, cx, cy, r, true);                      /* crisp outline */

    /* ground with a vine curl */
    kso_hline(c, 0, 102, 64, true);
    kso_px(c, 8, 100, true); kso_px(c, 9, 99, true); kso_px(c, 10, 99, true);
    kso_px(c, 55, 100, true); kso_px(c, 56, 99, true);

    kso_draw_text_centered(c, 32, 114, "OCT 31", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* stars behind the moon */
    for (int i = 0; i < 6; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 913u;
        int x = 2 + (int)((n >> 8) % 60u);
        int y = 2 + (int)((n >> 16) % 26u);
        if ((hash8(s->now_ms / 240u + (uint32_t)i * 5u) & 3u) != 0u) kso_px(c, x, y, true);
    }

    /* full moon with craters */
    kso_fill_circle(c, 48, 20, 8, true);
    kso_px(c, 46, 18, false);
    kso_px(c, 50, 22, false);
    kso_px(c, 49, 16, false);
    kso_px(c, 45, 22, false);

    /* bat crossing the sky, left to right, wrapping */
    int pos = (int)((s->now_ms / 55u) % 84u);
    int bx = 66 - pos;
    int by = 46 + (kso_sin32(s->now_ms / 280u) * 7) / 127;
    bat(c, bx, by, s->now_ms);

    /* ground line and scrolling marquee */
    kso_hline(c, 0, 104, 64, true);
    kso_draw_marquee_centered(c, 2, 60, 112, "HAPPY HALLOWEEN! ", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
