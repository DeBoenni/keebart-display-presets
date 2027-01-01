// Animation: always
/*
 * PoC 922 - "Recaman" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the Recamán sequence (the Numberphile one) advances one
 * term every 100 ms, N = (now_ms/100) % 65, and is rebuilt from scratch on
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
 *
 * Motion: each new arch is the HERO and grows with ease-out over 200 ms
 *   (two frames, so the growth reads at 10 fps), materializing through the
 *   Bayer matrix as it extends — no more instant arch pops. The arches
 *   themselves are literal semicircle arcs. ANTICIPATION: during the last
 *   100 ms of the 6500 ms cycle the head marker shrinks one frame before
 *   the wrap; FOLLOW-THROUGH: it fades back in through Bayer during the
 *   first 100 ms, and the n=/a= readouts lag one step (100 ms) behind the
 *   arches. SUPPORT stagger: the arches appear one per 100 ms step (natural
 *   sequence stagger) and the right-half readout rows re-reveal 100 ms
 *   apart after each wrap. TEXTURE: the axis ticks breathe through Bayer
 *   on a 6.4 s loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define REC_M     220      /* number line spans values 0..M */
#define REC_NMAX  64       /* N cycles through 0..64 */
#define REC_MS    100u     /* milliseconds per sequence step (1 frame) */
#define REC_CYCLE_MS 6500u /* 65 steps x 100 ms */
#define X0        2        /* leftmost pixel of the number line */
#define XW        60       /* pixels for the whole 0..M range */
#define AXIS_Y    104      /* y of the left number line */
#define VSTRETCH  9        /* vertical stretch of the arcs (portrait) */
#define PX0       6        /* plot origin x (n = 0) */
#define PW        52       /* pixels for n = 0..64 */
#define PY0       96       /* plot baseline y (a = 0) */
#define PH        78       /* pixels for a = 0..120 */
#define PVMAX     120      /* plot value range */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels.
 * Easing is interpolated between table entries (smooth at 10 fps). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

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

/* Upper half of the circle centred between the two endpoints on the axis.
 * frac (0..256) limits how much of the arch is drawn (ease-out growth of
 * the newest arch); level dithers it through Bayer while materializing. */
static void arc(kso_canvas_t *c, int p, int q, int frac, int level) {
    int xa = val_x(p), xb = val_x(q);
    int lo = xa < xb ? xa : xb;
    int hi = xa < xb ? xb : xa;
    int mx = (lo + hi) / 2;
    int r = (hi - lo) / 2;
    if (r <= 0) {                       /* endpoints collapse to one pixel */
        px_fade(c, mx, AXIS_Y, level);
        px_fade(c, mx, AXIS_Y - 1, level);
        return;
    }
    int xend = lo + ((hi - lo) * frac) / 256;
    for (int x = lo; x <= xend; x++) {
        int dx = x - mx;
        if (dx < 0) dx = -dx;
        int t = r * r - dx * dx;        /* squared height at this column */
        if (t < 0) t = 0;
        int dy = 0;
        while ((dy + 1) * (dy + 1) <= t) dy++;
        if (level >= 16) kso_px(c, x, AXIS_Y - dy * VSTRETCH, true);
        else px_fade(c, x, AXIS_Y - dy * VSTRETCH, level);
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

/* Growth fraction of arch n at cycle time cyc: ease-out over 200 ms
 * (two frames) starting at the arch's own step. */
static int arch_frac(uint32_t cyc, int n) {
    uint32_t age = cyc - (uint32_t)n * REC_MS;
    if (age >= 200u) return 256;
    return ease_out((int)(age * 256u / 200u));
}

static void render_left(kso_canvas_t *c, const kso_state_t *s,
                        const uint16_t *a, int n_max) {
    uint32_t cyc = s->now_ms % REC_CYCLE_MS;
    /* follow-through: readouts lag one step (100 ms) behind the arches */
    int n_show = (n_max == 0) ? REC_NMAX : n_max - 1;

    kso_draw_text_centered(c, 32, 2, "RECAMAN", true);

    /* number line with ticks every 55 units; TEXTURE: ticks breathe
     * through Bayer (6.4 s) */
    kso_hline(c, X0, AXIS_Y, XW + 1, true);
    int tlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    for (int v = 0; v <= REC_M; v += 55) {
        for (int j = 0; j < 4; j++) px_fade(c, val_x(v), AXIS_Y + j, tlevel);
    }
    kso_draw_text(c, 1, AXIS_Y + 5, "0", true);
    kso_draw_text_centered(c, val_x(110), AXIS_Y + 5, "110", true);
    kso_draw_text(c, 62 - 17, AXIS_Y + 5, "220", true);

    /* one arch per sequence step (natural 100 ms stagger); the newest
     * arch grows with ease-out and materializes through Bayer */
    for (int n = 1; n <= n_max; n++) {
        int frac = arch_frac(cyc, n);
        int level = 8 + (frac * 8) / 256;   /* 8..16 while growing */
        arc(c, a[n - 1], a[n], frac, level);
    }

    /* head marker on a(N); anticipation shrink during the last 100 ms of
     * the cycle, Bayer fade-in during the first 100 ms (follow-through) */
    int hr = 1 + (s->wpm > 60 ? 1 : 0);
    if (cyc >= REC_CYCLE_MS - 100u) hr -= 1;
    if (hr < 1) hr = 1;
    int hfade = 16;
    if (cyc < 100u) hfade = (ease_out((int)(cyc * 256u / 100u)) * 16) / 256;
    int hx = val_x(a[n_max]);
    if (hfade >= 16) kso_fill_circle(c, hx, AXIS_Y - 2, hr, true);
    else px_fade(c, hx, AXIS_Y - 2, hfade);

    kso_draw_text(c, 2, AXIS_Y + 15, "n=", true);
    draw_u32(c, 14, AXIS_Y + 15, (uint32_t)n_show);
    kso_draw_text(c, 34, AXIS_Y + 15, "a=", true);
    draw_u32(c, 46, AXIS_Y + 15, a[n_show]);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s,
                         const uint16_t *a, int n_max) {
    uint32_t cyc = s->now_ms % REC_CYCLE_MS;
    int n_show = (n_max == 0) ? REC_NMAX : n_max - 1;

    kso_draw_text_centered(c, 32, 2, "PLOT a(n)", true);

    /* framed axes: y from PVMAX down to 0, x for n = 0..64; TEXTURE: ticks
     * breathe through Bayer (6.4 s) */
    kso_vline(c, PX0, 14, PY0 - 14 + 1, true);
    kso_hline(c, PX0, PY0, 55, true);
    int tlevel = 10 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;
    for (int v = 0; v <= PVMAX; v += 40) {
        for (int i = 0; i < 3; i++) px_fade(c, PX0 - 2 + i, plot_y(v), tlevel);
    }
    for (int n = 0; n <= REC_NMAX; n += 16) {
        for (int j = 0; j < 4; j++) px_fade(c, plot_x(n), PY0 + j, tlevel);
    }
    kso_draw_text(c, 56, PY0 + 4, "n", true);

    /* the curve a(n) vs n, one dot per term */
    for (int n = 1; n <= n_max; n++) {
        kso_line(c, plot_x(n - 1), plot_y(a[n - 1]),
                    plot_x(n),     plot_y(a[n]), true);
        kso_px(c, plot_x(n), plot_y(a[n]), true);
    }
    if (n_max > 0) {
        int hr = 1;
        if (cyc >= REC_CYCLE_MS - 100u) hr = 0;   /* anticipation shrink */
        int hfade = 16;
        if (cyc < 100u) hfade = (ease_out((int)(cyc * 256u / 100u)) * 16) / 256;
        if (hfade >= 16) kso_fill_circle(c, plot_x(n_max), plot_y(a[n_max]), hr, true);
        else px_fade(c, plot_x(n_max), plot_y(a[n_max]), hfade);
    }

    /* SUPPORT stagger: readout rows re-reveal 100 ms apart after the wrap;
     * values lag one step (100 ms follow-through) */
    kso_draw_text(c, 2, 106, "n=", true);
    draw_u32(c, 14, 106, (uint32_t)n_show);
    if (cyc >= 100u) {
        kso_draw_text(c, 34, 106, "a=", true);
        draw_u32(c, 46, 106, a[n_show]);
    }
    if (cyc >= 200u) {
        kso_draw_text(c, 2, 116, "w=", true);
        draw_u32(c, 14, 116, s->wpm);
    }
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
