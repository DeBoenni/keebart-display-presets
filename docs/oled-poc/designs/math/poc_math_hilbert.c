// Animation: always
/*
 * PoC 910 - "Hilbert + Dragon" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: two classic math curves rebuilt from scratch every frame as
 * pure integer arithmetic on now_ms, so a frame is a pure function of
 * (state, now_ms). Left reveals a Hilbert curve point by point with the
 * standard iterative d2xy bit algorithm; right folds a Heighway dragon from
 * the paperfolding turn rule (turn k is a left turn iff k & ((k & -k) << 1)),
 * drawn in 2 px steps from a fixed origin.
 *
 * Left:  Hilbert curve on a 64x64 field, order cycling 4/5/6 with now_ms
 *        (cell size 4/2/1 px so every order fills the square); the first K
 *        points of the polyline are drawn.
 * Right: Heighway dragon grown from a fixed origin, N segments per frame,
 *        with a "FOLD n" readout.
 *
 * Motion: both reveals are eased — the Hilbert point count and the dragon
 *   segment count advance with ease-in-out over 32 s / 16 s cycles (slow
 *   start, fast middle, gentle settle) instead of linear sawtooths, so the
 *   HERO curves draw themselves organically. Order changes are 200 ms Bayer
 *   crossfades: the new order materializes as dithered dots while the
 *   previous order ghosts out. ANTICIPATION: the head dot shrinks one frame
 *   (100 ms) before each reveal wraps; FOLLOW-THROUGH: it fades back in
 *   through Bayer one frame after, the ORD label lags 100 ms behind the
 *   order change, the PTS number is staggered a further 100 ms, and the
 *   FOLD readout lags 100 ms behind SEG. TEXTURE: corner dots (left) and
 *   the header/footer rules (right) breathe through Bayer on a 6.4 s loop.
 *   All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define HIL_TOP    10        /* first field row of the Hilbert square */
#define HIL_ORDER0 4         /* smallest Hilbert order shown */
#define ORDER_MS   1000u     /* dwell per order (100 ms quantum) */
#define K_CYCLE_MS 32000u    /* eased reveal cycle for the Hilbert curve */
#define K_MAX      4097u     /* global point-count ceiling */
#define DRAG_OX    20        /* fixed dragon origin (screen px) */
#define DRAG_OY    30
#define DRAG_NMAX  1024u     /* max segments: bbox 64x96 px at 2 px steps */
#define DRAG_CYCLE_MS 16000u /* eased reveal cycle for the dragon */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Standard iterative d2xy: distance d along an order-`order` Hilbert curve on
 * a (1<<order) x (1<<order) grid -> grid coords (x, y). Bounded bit loop. */
static void hilbert_d2xy(int order, uint32_t d, int *ox, int *oy) {
    int n = 1 << order;
    int x = 0, y = 0;
    uint32_t t = d;
    for (int s = 1; s < n; s <<= 1) {
        int rx = (int)(1u & (t >> 1));
        int ry = (int)(1u & (t ^ (uint32_t)rx));
        if (ry == 0) {
            if (rx == 1) {
                x = s - 1 - x;
                y = s - 1 - y;
            }
            int tmp = x; x = y; y = tmp;
        }
        x += s * rx;
        y += s * ry;
        t >>= 2;
    }
    *ox = x;
    *oy = y;
}

/* Unsigned decimal, right-aligned at x. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Head radius follows typing speed (wpm drives intensity, never layout). */
static int head_radius(const kso_state_t *s) {
    int r = 1 + (int)(s->wpm / 64u);
    if (r > 2) r = 2;
    return r;
}

/* Draw the first k points of an order-`order` Hilbert curve. fade 16 draws
 * the solid polyline; lower levels draw Bayer-dithered dots (materialize /
 * ghost). Returns the tip through tx, ty. */
static void draw_hilbert(kso_canvas_t *c, int order, int cell, uint32_t k,
                         int fade, int *tx, int *ty) {
    int gx, gy;
    hilbert_d2xy(order, 0, &gx, &gy);
    int px = gx * cell;
    int py = HIL_TOP + ((1 << order) - 1 - gy) * cell;   /* y axis flips */
    for (uint32_t d = 1; d <= k; d++) {
        hilbert_d2xy(order, d, &gx, &gy);
        int nx = gx * cell;
        int ny = HIL_TOP + ((1 << order) - 1 - gy) * cell;
        if (fade >= 16) kso_line(c, px, py, nx, ny, true);
        else if (fade > 0) px_fade(c, nx, ny, fade);
        px = nx;
        py = ny;
    }
    *tx = px;
    *ty = py;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int order = HIL_ORDER0 + (int)((t / ORDER_MS) % 3u);
    uint32_t t_ord = t % ORDER_MS;
    int cell = 1 << (6 - order);            /* px per curve cell: fills 64x64 */
    uint32_t maxd = 1u << (2 * order);       /* 4^order distances on the curve */
    uint32_t cyc = t % K_CYCLE_MS;
    /* HERO: eased reveal — ease-in-out over the 32 s cycle */
    uint32_t kg = (uint32_t)((K_MAX * (uint32_t)ease_in_out((int)(cyc * 256u / K_CYCLE_MS))) / 256u);
    uint32_t k = kg > maxd ? maxd : kg;
    /* order crossfade: new order materializes as Bayer dots over 200 ms */
    int fade = 16;
    if (t_ord < 200u) fade = (ease_out((int)(t_ord * 256u / 200u)) * 16) / 256;

    kso_draw_text_centered(c, 32, 2, "HILBERT", true);
    kso_rect(c, 0, 9, 64, 66, true);

    /* TEXTURE: corner dots breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(t / 200u) * 4) / 127;   /* 2..10 */
    px_fade(c, 0, 9, clevel);
    px_fade(c, 63, 9, clevel);
    px_fade(c, 0, 74, clevel);
    px_fade(c, 63, 74, clevel);

    /* ghost of the previous order fading out during the crossfade */
    if (fade < 16) {
        int porder = HIL_ORDER0 + (int)(((t / ORDER_MS) + 2u) % 3u);
        int pcell = 1 << (6 - porder);
        uint32_t pmaxd = 1u << (2 * porder);
        uint32_t pk = kg > pmaxd ? pmaxd : kg;
        int gx2, gy2;
        draw_hilbert(c, porder, pcell, pk, 16 - fade, &gx2, &gy2);
    }

    int tx, ty;
    draw_hilbert(c, order, cell, k, fade, &tx, &ty);

    /* head dot: anticipation shrink one frame before the reveal wraps,
     * Bayer fade-in one frame after (follow-through) */
    int hr = head_radius(s);
    if (cyc >= K_CYCLE_MS - 100u) hr -= 1;
    if (hr < 1) hr = 1;
    int hfade = 16;
    if (cyc < 200u) hfade = (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    int hl = (hfade * fade) / 16;
    if (hl >= 16) kso_fill_circle(c, tx, ty, hr, true);
    else if (hl > 0) px_fade(c, tx, ty, hl);

    /* reveal progress bar (telemetry: stays linear) */
    kso_rect(c, 2, 98, 60, 5, true);
    int fw = (int)(58u * k / maxd);
    if (fw > 0) kso_fill_rect(c, 3, 99, fw, 3, true);

    /* follow-through + stagger: ORD lags 100 ms behind the order change,
     * the PTS number a further 100 ms */
    int order_shown = (t_ord < 100u)
        ? HIL_ORDER0 + (int)(((t / ORDER_MS) + 2u) % 3u) : order;
    char ord[2] = { (char)('0' + order_shown), '\0' };
    kso_draw_text(c, 2, 110, "ORD", true);
    kso_draw_text(c, 26, 110, ord, true);
    kso_draw_text(c, 2, 120, "PTS", true);
    if (t_ord >= 100u) draw_u32(c, 26, 120, k);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t cyc = t % DRAG_CYCLE_MS;
    /* HERO: eased fold — ease-in-out over the 16 s cycle */
    uint32_t n = 1u + (uint32_t)(((DRAG_NMAX - 1u) *
        (uint32_t)ease_in_out((int)(cyc * 256u / DRAG_CYCLE_MS))) / 256u);
    /* follow-through: FOLD derives from the segment count 100 ms ago */
    uint32_t cyc_lag = (cyc > 100u) ? cyc - 100u : 0u;
    uint32_t n_lag = 1u + (uint32_t)(((DRAG_NMAX - 1u) *
        (uint32_t)ease_in_out((int)(cyc_lag * 256u / DRAG_CYCLE_MS))) / 256u);

    kso_draw_text_centered(c, 32, 2, "DRAGON", true);
    /* TEXTURE: header/footer rules breathing through Bayer (6.4 s) */
    int rlevel = 10 + (kso_sin32(t / 200u) * 4) / 127;   /* 6..14 */
    for (int x = 0; x < 64; x++) {
        px_fade(c, x, 8, rlevel);
        px_fade(c, x, 107, rlevel);
    }

    int x = DRAG_OX, y = DRAG_OY;
    int dx = 1, dy = 0;                                /* facing east */
    kso_px(c, x, y, true);
    for (uint32_t k = 1; k <= n; k++) {
        if (k >= 2u) {
            uint32_t kk = k - 1u;               /* turn between segs k-1, k */
            uint32_t low = kk & (0u - kk);
            if ((kk & (low << 1)) != 0u) {      /* paperfolding left turn */
                int tmp = dx; dx = dy; dy = -tmp;
            } else {                           /* right turn */
                int tmp = dx; dx = -dy; dy = tmp;
            }
        }
        int nx = x + 2 * dx;                   /* 2 px fold step */
        int ny = y + 2 * dy;
        kso_line(c, x, y, nx, ny, true);
        x = nx;
        y = ny;
    }
    /* head dot: anticipation shrink + Bayer fade-in around the wrap */
    int hr = head_radius(s);
    if (cyc >= DRAG_CYCLE_MS - 100u) hr -= 1;
    if (hr < 1) hr = 1;
    int hfade = 16;
    if (cyc < 200u) hfade = (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    if (hfade >= 16) kso_fill_circle(c, x, y, hr, true);
    else if (hfade > 0) px_fade(c, x, y, hfade);

    /* fold progress bar (telemetry: stays linear) */
    kso_rect(c, 2, 98, 60, 5, true);
    int fw = (int)(58u * n / DRAG_NMAX);
    if (fw > 0) kso_fill_rect(c, 3, 99, fw, 3, true);

    int folds = 0;
    while (folds < 31 && (1u << folds) < n_lag) folds++;
    kso_draw_text(c, 2, 112, "FOLD", true);
    draw_u32(c, 32, 112, (uint32_t)folds);
    kso_draw_text(c, 2, 122, "SEG", true);
    draw_u32(c, 26, 122, n);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
