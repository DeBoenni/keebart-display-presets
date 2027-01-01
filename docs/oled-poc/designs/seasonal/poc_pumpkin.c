// Animation: always
/*
 * PoC 36 — "Jack-o-Lantern" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps. The pumpkin body is painted filled and the face carved
 * back out; the candle flame radius follows a deterministic 100 ms clock and
 * its halo breathes on a slow eased cycle, flaring on a fresh keypress. The
 * bat swoops across the right sky on an eased arc and the marquee scrolls
 * with now_ms.
 *
 * Left:  jack-o-lantern with carved triangle eyes, nose and jagged grin, a
 *        flickering candle on the stem, twinkling stars, ground, "OCT 31".
 * Right: full moon with craters and a dithered halo, a flapping bat crossing
 *        the sky on an eased swoop arc, and a scrolling "HAPPY HALLOWEEN!"
 *        marquee along the bottom.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the candle — on a fresh keypress the flame dips for 100 ms and
 *            the halo holds its breath (anticipation), the flame flares on
 *            ease_out over 400 ms with a full dithered halo, then the halo
 *            fades on ease_in over 200 ms (follow-through).
 *   SUPPORT: the bat — 6000 ms cycle, 4000 ms crossing on ease_in_out with
 *            a sine swoop arc and 100 ms wing flaps, then 2000 ms offscreen
 *            rest.
 *   TEXTURE: stars twinkle on Bayer-dithered levels (200 ms re-roll), the
 *            moon halo breathes on a 4000 ms eased cycle, the marquee
 *            scrolls (continuous loop).
 *   Anchor:  pumpkin body, face, ground and OCT 31 hold still (restraint).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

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

/* Thin ring outline on a Bayer dither; r=1 is a plus shape. */
static void ring_dither(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) dpx(c, cx + dx, cy + dy, level);
        }
    }
}

/* Bat silhouette at (x,y); wing tips lift on alternate 100 ms flap frames. */
static void bat(kso_canvas_t *c, int x, int y, uint32_t now_ms) {
    int lift = ((now_ms / 100u) & 1u) != 0u ? 4 : 0;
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
    /* twinkling stars: Bayer-dithered levels re-rolled every 200 ms */
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 1103515245u + 77u;
        int x = 2 + (int)((n >> 9) % 60u);
        int y = 2 + (int)((n >> 17) % 24u);
        int level = 3 + (int)(hash8(s->now_ms / 200u + (uint32_t)i) & 7u);
        dpx(c, x, y, level);
    }

    /* candle flame: 100 ms flicker clock plus a keypress flare with
     * anticipation dip and follow-through halo fade */
    uint32_t age = s->now_ms - s->last_press_ms;
    int fx = 32 + (kso_sin32(s->now_ms / 100u) * 1) / 127;
    int fy = 30;
    int fr = 1 + (int)((s->now_ms / 100u) % 3u);   /* 1..3, always flickers */
    int halo = 4 + (kso_sin32(s->now_ms / 500u) * 3) / 127;  /* 1..7 ambient */
    if (age < 100u) {
        if (fr > 1) fr -= 1;                       /* anticipation dip */
        halo = 0;                                  /* halo holds its breath */
    } else if (age < 500u) {
        fr += ease_out((int)((age - 100u) * 256u / 400u)) / 128;
        halo = 16;                                 /* flare */
    } else if (age < 700u) {
        halo = 16 - (ease_in((int)((age - 500u) * 256u / 200u)) * 16) / 256;
    }
    if (fr > 5) fr = 5;
    if (halo > 0) ring_dither(c, fx, fy, fr + 2, halo);
    kso_fill_circle(c, fx, fy, fr, true);
    /* candle body and stem */
    kso_rect(c, 29, fy + 4, 7, 8, true);
    kso_fill_rect(c, 30, 46, 5, 7, true);

    /* pumpkin body, filled, then ridges and face carved back out (anchor) */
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
    for (int dy = -r; dy <= r; dy++) {              /* crisp outline */
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, true);
        }
    }

    /* ground with a vine curl */
    kso_hline(c, 0, 102, 64, true);
    kso_px(c, 8, 100, true); kso_px(c, 9, 99, true); kso_px(c, 10, 99, true);
    kso_px(c, 55, 100, true); kso_px(c, 56, 99, true);

    kso_draw_text_centered(c, 32, 114, "OCT 31", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* stars behind the moon, dithered twinkle */
    for (int i = 0; i < 6; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 913u;
        int x = 2 + (int)((n >> 8) % 60u);
        int y = 2 + (int)((n >> 16) % 26u);
        int level = 3 + (int)(hash8(s->now_ms / 200u + (uint32_t)i * 5u) & 7u);
        dpx(c, x, y, level);
    }

    /* full moon with craters, plus a Bayer-dithered halo breathing on a
     * 4000 ms eased cycle */
    kso_fill_circle(c, 48, 20, 8, true);
    kso_px(c, 46, 18, false);
    kso_px(c, 50, 22, false);
    kso_px(c, 49, 16, false);
    kso_px(c, 45, 22, false);
    uint32_t mp = s->now_ms % 4000u;
    int hlevel = mp < 2000u
        ? 2 + (ease_out((int)(mp * 256u / 2000u)) * 4) / 256
        : 6 - (ease_in((int)((mp - 2000u) * 256u / 2000u)) * 4) / 256;
    for (int a = 0; a < 12; a++) {
        int hx = 48 + (kso_sin32((uint32_t)a * 3u + 8u) * 11) / 127;
        int hy = 20 + (kso_sin32((uint32_t)a * 3u) * 11) / 127;
        dpx(c, hx, hy, hlevel);
    }

    /* bat swooping across the sky: 6000 ms cycle, 4000 ms crossing on
     * ease_in_out with a sine arc, then 2000 ms offscreen rest */
    uint32_t cyc = s->now_ms % 6000u;
    if (cyc < 4000u) {
        int p = ease_in_out((int)(cyc * 256u / 4000u));
        int bx = 66 - (p * 84) / 256;                 /* 66..-18 */
        int arc = (kso_sin32(cyc * 16u / 4000u) * 7) / 127;
        int by = 46 + (kso_sin32(s->now_ms / 300u) * 7) / 127 + arc;
        bat(c, bx, by, s->now_ms);
    }

    /* ground line and scrolling marquee (continuous loop) */
    kso_hline(c, 0, 104, 64, true);
    kso_draw_marquee_centered(c, 2, 60, 112, "HAPPY HALLOWEEN! ", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
