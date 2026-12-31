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
 *        points of the polyline are drawn, K = (now_ms/8) % 4097.
 * Right: Heighway dragon grown from a fixed origin, N segments per frame,
 *        N = (now_ms/16) % 1024 + 1, with a "FOLD n" readout.
 */
#include "oled_canvas.h"

#define HIL_TOP    10        /* first field row of the Hilbert square */
#define HIL_ORDER0 4         /* smallest Hilbert order shown */
#define DRAG_OX    20        /* fixed dragon origin (screen px) */
#define DRAG_OY    30
#define DRAG_NMAX  1024u     /* max segments: bbox 64x96 px at 2 px steps */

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int order = HIL_ORDER0 + (int)((s->now_ms / 1024u) % 3u);
    int cell = 1 << (6 - order);            /* px per curve cell: fills 64x64 */
    uint32_t maxd = 1u << (2 * order);       /* 4^order distances on the curve */
    uint32_t k = (s->now_ms / 8u) % 4097u;  /* points revealed so far */
    if (k > maxd) k = maxd;

    kso_draw_text_centered(c, 32, 2, "HILBERT", true);
    kso_rect(c, 0, 9, 64, 66, true);

    int gx, gy;
    hilbert_d2xy(order, 0, &gx, &gy);
    int px = gx * cell;
    int py = HIL_TOP + ((1 << order) - 1 - gy) * cell;   /* y axis flips */
    for (uint32_t d = 1; d <= k; d++) {
        hilbert_d2xy(order, d, &gx, &gy);
        int nx = gx * cell;
        int ny = HIL_TOP + ((1 << order) - 1 - gy) * cell;
        kso_line(c, px, py, nx, ny, true);
        px = nx;
        py = ny;
    }
    kso_fill_circle(c, px, py, head_radius(s), true);

    /* reveal progress bar, K out of the order's point count */
    kso_rect(c, 2, 98, 60, 5, true);
    int fw = (int)(58u * k / maxd);
    if (fw > 0) kso_fill_rect(c, 3, 99, fw, 3, true);

    char ord[2] = { (char)('0' + order), '\0' };
    kso_draw_text(c, 2, 110, "ORD", true);
    kso_draw_text(c, 26, 110, ord, true);
    kso_draw_text(c, 2, 120, "PTS", true);
    draw_u32(c, 26, 120, k);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n = (s->now_ms / 16u) % DRAG_NMAX + 1u;   /* segments drawn */

    kso_draw_text_centered(c, 32, 2, "DRAGON", true);
    kso_hline(c, 0, 8, 64, true);
    kso_hline(c, 0, 107, 64, true);

    int x = DRAG_OX, y = DRAG_OY;
    int dx = 1, dy = 0;                                /* facing east */
    kso_px(c, x, y, true);
    for (uint32_t k = 1; k <= n; k++) {
        if (k >= 2u) {
            uint32_t kk = k - 1u;               /* turn between segs k-1, k */
            uint32_t low = kk & (0u - kk);
            if ((kk & (low << 1)) != 0u) {      /* paperfolding left turn */
                int t = dx; dx = dy; dy = -t;
            } else {                           /* right turn */
                int t = dx; dx = -dy; dy = t;
            }
        }
        int nx = x + 2 * dx;                   /* 2 px fold step */
        int ny = y + 2 * dy;
        kso_line(c, x, y, nx, ny, true);
        x = nx;
        y = ny;
    }
    kso_fill_circle(c, x, y, head_radius(s), true);

    /* fold progress bar */
    kso_rect(c, 2, 98, 60, 5, true);
    int fw = (int)(58u * n / DRAG_NMAX);
    if (fw > 0) kso_fill_rect(c, 3, 99, fw, 3, true);

    int folds = 0;
    while (folds < 31 && (1u << folds) < n) folds++;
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
