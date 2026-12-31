// Animation: always
/*
 * PoC 922 - "Recaman" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the Recamán sequence (the Numberphile one) advances one
 * term every 60 ms, N = (now_ms/60) % 65, and is rebuilt from scratch on
 * every frame, so a frame is a pure function of (state, now_ms).
 * a(0) = 0; a(n) = a(n-1) - n when that is positive and not yet seen,
 * otherwise a(n) = a(n-1) + n.
 *
 * Left:  the number line 0..220 on a horizontal axis; every step n draws
 *        the upper half of the circle centred between a(n-1) and a(n)
 *        (stretched vertically because the panel is portrait). A head
 *        marker sits on a(N), with "n=.." / "a=.." below the axis.
 * Right: a line plot of a(n) against n on framed axes with ticks, plus
 *        "n=..", "a=.." and "w=.." text rows.
 */
#include "oled_canvas.h"

#define REC_M     220      /* number line spans values 0..M */
#define REC_NMAX  64       /* N cycles through 0..64 */
#define REC_MS    60u      /* milliseconds per sequence step */
#define X0        2        /* leftmost pixel of the number line */
#define XW        60       /* pixels for the whole 0..M range */
#define AXIS_Y    104      /* y of the left number line */
#define VSTRETCH  9        /* vertical stretch of the arcs (portrait) */
#define PX0       6        /* plot origin x (n = 0) */
#define PW        52       /* pixels for n = 0..64 */
#define PY0       96       /* plot baseline y (a = 0) */
#define PH        78       /* pixels for a = 0..120 */
#define PVMAX     120      /* plot value range */

/* value -> pixel x on the left number line */
static int val_x(int v) {
    return X0 + (v * XW) / REC_M;
}

/* n -> pixel x in the right plot */
static int plot_x(int n) {
    return PX0 + (n * PW) / REC_NMAX;
}

/* value -> pixel y in the right plot */
static int plot_y(int v) {
    return PY0 - (v * PH) / PVMAX;
}

/* Rebuild the first n_max+1 terms of the Recamán sequence from a fixed seed. */
static void recaman(uint16_t *a, uint8_t *seen, int n_max) {
    for (int i = 0; i < 256; i++) seen[i] = 0;
    a[0] = 0;
    seen[0] = 1;
    for (int n = 1; n <= n_max; n++) {
        int prev = a[n - 1];
        int cand = prev - n;
        int v;
        if (cand > 0 && cand < 256 && !seen[cand]) v = cand;
        else v = prev + n;
        a[n] = (uint16_t)v;
        if (v < 256) seen[v] = 1;
    }
}

/* Upper half of the circle centred between the two endpoints on the axis. */
static void arc(kso_canvas_t *c, int p, int q) {
    int xa = val_x(p), xb = val_x(q);
    int lo = xa < xb ? xa : xb;
    int hi = xa < xb ? xb : xa;
    int mx = (lo + hi) / 2;
    int r = (hi - lo) / 2;
    if (r <= 0) {                       /* endpoints collapse to one pixel */
        kso_px(c, mx, AXIS_Y, true);
        kso_px(c, mx, AXIS_Y - 1, true);
        return;
    }
    for (int x = lo; x <= hi; x++) {
        int dx = x - mx;
        if (dx < 0) dx = -dx;
        int t = r * r - dx * dx;        /* squared height at this column */
        if (t < 0) t = 0;
        int dy = 0;
        while ((dy + 1) * (dy + 1) <= t) dy++;
        kso_px(c, x, AXIS_Y - dy * VSTRETCH, true);
    }
}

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

static void render_left(kso_canvas_t *c, const kso_state_t *s,
                        const uint16_t *a, int n_max) {
    kso_draw_text_centered(c, 32, 2, "RECAMAN", true);

    /* number line with ticks every 55 units */
    kso_hline(c, X0, AXIS_Y, XW + 1, true);
    for (int v = 0; v <= REC_M; v += 55) {
        kso_vline(c, val_x(v), AXIS_Y, 4, true);
    }
    kso_draw_text(c, 1, AXIS_Y + 5, "0", true);
    kso_draw_text_centered(c, val_x(110), AXIS_Y + 5, "110", true);
    kso_draw_text(c, 62 - 17, AXIS_Y + 5, "220", true);

    /* one arch per sequence step */
    for (int n = 1; n <= n_max; n++) arc(c, a[n - 1], a[n]);

    /* head marker on a(N); typing harder makes it fatter */
    int hr = 1 + (s->wpm > 60 ? 1 : 0);
    kso_fill_circle(c, val_x(a[n_max]), AXIS_Y - 2, hr, true);

    kso_draw_text(c, 2, AXIS_Y + 15, "n=", true);
    draw_u32(c, 14, AXIS_Y + 15, (uint32_t)n_max);
    kso_draw_text(c, 34, AXIS_Y + 15, "a=", true);
    draw_u32(c, 46, AXIS_Y + 15, a[n_max]);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s,
                         const uint16_t *a, int n_max) {
    kso_draw_text_centered(c, 32, 2, "PLOT a(n)", true);

    /* framed axes: y from PVMAX down to 0, x for n = 0..64 */
    kso_vline(c, PX0, 14, PY0 - 14 + 1, true);
    kso_hline(c, PX0, PY0, 55, true);
    for (int v = 0; v <= PVMAX; v += 40) {
        kso_hline(c, PX0 - 2, plot_y(v), 3, true);      /* y ticks */
    }
    for (int n = 0; n <= REC_NMAX; n += 16) {
        kso_vline(c, plot_x(n), PY0, 4, true);           /* x ticks */
    }
    kso_draw_text(c, 56, PY0 + 4, "n", true);

    /* the curve a(n) vs n, one dot per term */
    for (int n = 1; n <= n_max; n++) {
        kso_line(c, plot_x(n - 1), plot_y(a[n - 1]),
                    plot_x(n),     plot_y(a[n]), true);
        kso_px(c, plot_x(n), plot_y(a[n]), true);
    }
    if (n_max > 0) {
        kso_fill_circle(c, plot_x(n_max), plot_y(a[n_max]), 1, true);
    }

    kso_draw_text(c, 2, 106, "n=", true);
    draw_u32(c, 14, 106, (uint32_t)n_max);
    kso_draw_text(c, 34, 106, "a=", true);
    draw_u32(c, 46, 106, a[n_max]);
    kso_draw_text(c, 2, 116, "w=", true);
    draw_u32(c, 14, 116, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    uint16_t a[REC_NMAX + 1];
    uint8_t seen[256];
    int n_max = (int)((s->now_ms / REC_MS) % (uint32_t)(REC_NMAX + 1));
    recaman(a, seen, n_max);
    if (s->is_left) render_left(c, s, a, n_max);
    else render_right(c, s, a, n_max);
}
