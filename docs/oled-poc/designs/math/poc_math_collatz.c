// Animation: balanced
/*
 * PoC 912 - "Collatz Hailstone" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a modest redraw cadence, and every frame is a pure function
 * of (state, now_ms) - no static mutable state, no heap, no floats. The
 * Collatz (hailstone) map is iterated in plain integers: n -> n/2 when even,
 * n -> 3n+1 when odd, until n reaches 1.
 *
 * Left:  bar chart of the total stopping time for start values n = 1..40
 *        along the bottom; the current n cycles with now_ms and gets a
 *        highlight box, while a scan line sweeps across the chart.
 * Right: the trajectory of the current n as a line graph (step index vs
 *        value, autoscaled to the field) with a marker riding the path,
 *        plus the texts "n=.." and "STEPS ..".
 */
#include "oled_canvas.h"

#define CYCLE_MS 400u                 /* ms spent on each start value n    */
#define N_CNT    40u                  /* start values n = 1..40            */
#define CH_X0    2                    /* left bar chart x range            */
#define CH_X1    61
#define CH_TOP   12                   /* bar chart vertical range          */
#define CH_BASE  100
#define GR_X0    4                    /* right graph x range               */
#define GR_X1    62
#define GR_TOP   12                   /* graph vertical range              */
#define GR_BASE  104

/* One hailstone step; trajectories from n <= 40 stay far inside int32. */
static uint32_t collatz_step(uint32_t v) {
    if ((v & 1u) != 0u) return 3u * v + 1u;
    return v >> 1;
}

/* Total stopping time of n (steps until 1) plus the peak value reached. */
static uint32_t collatz_run(uint32_t n, uint32_t *peak) {
    uint32_t v = n;
    uint32_t mx = n;
    uint32_t steps = 0u;
    while (v != 1u && steps < 4000u) {   /* bounded loop, guard only */
        v = collatz_step(v);
        if (v > mx) mx = v;
        steps++;
    }
    if (peak != NULL) *peak = mx;
    return steps;
}

static uint32_t collatz_steps(uint32_t n) {
    return collatz_run(n, NULL);
}

/* Compose "pfx" + decimal v into buf (NUL-terminated, bounded). */
static void label_u32(char *buf, int buf_sz, const char *pfx, uint32_t v) {
    char tmp[10];
    int i = 0, n = 0;
    uint32_t t = v;
    while (pfx[i] != '\0' && i < buf_sz - 1) { buf[i] = pfx[i]; i++; }
    if (t == 0u) tmp[n++] = '0';
    while (t > 0u) { tmp[n++] = (char)('0' + (int)(t % 10u)); t /= 10u; }
    while (n > 0 && i < buf_sz - 1) buf[i++] = tmp[--n];
    buf[i] = '\0';
}

static void draw_label(kso_canvas_t *c, int x, int y, const char *pfx, uint32_t v) {
    char buf[16];
    label_u32(buf, (int)sizeof(buf), pfx, v);
    kso_draw_text(c, x, y, buf, true);
}

static void draw_label_centered(kso_canvas_t *c, int cx, int y, const char *pfx, uint32_t v) {
    char buf[16];
    label_u32(buf, (int)sizeof(buf), pfx, v);
    kso_draw_text_centered(c, cx, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int st[N_CNT];                       /* stopping time per n, computed fresh */
    int max_st = 1;
    const int fh = CH_BASE - CH_TOP;

    for (int i = 0; i < (int)N_CNT; i++) {
        st[i] = (int)collatz_steps((uint32_t)i + 1u);
        if (st[i] > max_st) max_st = st[i];
    }

    kso_draw_text_centered(c, 32, 2, "STOP TIME", true);
    kso_hline(c, CH_X0, CH_BASE + 1, CH_X1 - CH_X0 + 1, true);

    /* bars, one column per start value, height scaled to the tallest */
    for (int i = 0; i < (int)N_CNT; i++) {
        int x = CH_X0 + (i * (CH_X1 - CH_X0)) / ((int)N_CNT - 1);
        int h = (st[i] * fh) / max_st;
        if (h < 1) h = 1;
        kso_vline(c, x, CH_BASE - h + 1, h, true);
    }

    /* the current n cycles with now_ms and gets a highlight box */
    int idx = (int)((s->now_ms / CYCLE_MS) % N_CNT);
    int cx = CH_X0 + (idx * (CH_X1 - CH_X0)) / ((int)N_CNT - 1);
    int ch = (st[idx] * fh) / max_st;
    if (ch < 1) ch = 1;
    kso_rect(c, cx - 1, CH_BASE - ch - 2, 3, ch + 3, true);

    /* scan line sweeping the chart; typing eases its speed, not the layout */
    uint32_t period = 30u + (uint32_t)s->wpm / 4u;      /* >= 30, never 0 */
    int sx = CH_X0 + (int)((s->now_ms / period) % (uint32_t)(CH_X1 - CH_X0 + 1));
    kso_vline(c, sx, CH_TOP, CH_BASE - CH_TOP + 1, true);

    kso_draw_text(c, 2, 104, "1", true);
    kso_draw_text(c, 52, 104, "40", true);
    draw_label_centered(c, 32, 112, "n=", (uint32_t)(idx + 1));
    kso_draw_text_centered(c, 32, 120, "OF 40", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n = (s->now_ms / CYCLE_MS) % N_CNT + 1u;
    uint32_t peak = n;
    uint32_t steps = collatz_run(n, &peak);
    if (peak < 1u) peak = 1u;
    int denom = steps > 0u ? (int)steps : 1;

    kso_draw_text_centered(c, 32, 2, "TRAJECTORY", true);

    /* axes with quarter ticks on the value axis */
    kso_vline(c, GR_X0, GR_TOP, GR_BASE - GR_TOP + 1, true);
    kso_hline(c, GR_X0, GR_BASE, GR_X1 - GR_X0 + 1, true);
    for (int t = 1; t <= 3; t++) {
        int yt = GR_BASE - (t * (GR_BASE - GR_TOP)) / 4;
        kso_hline(c, GR_X0 - 2, yt, 2, true);
    }

    /* trajectory polyline: step index on x, value on y (autoscaled to peak);
       a marker rides the path with now_ms */
    uint32_t marker = (s->now_ms / 110u) % (steps + 1u);
    uint32_t v = n;
    int px = GR_X0, py = GR_BASE;
    for (uint32_t k = 0u; k <= steps; k++) {
        int x = GR_X0 + (int)((k * (uint32_t)(GR_X1 - GR_X0)) / (uint32_t)denom);
        int y = GR_BASE - (int)((v * (uint32_t)(GR_BASE - GR_TOP)) / peak);
        if (k > 0u) kso_line(c, px, py, x, y, true);
        kso_px(c, x, y, true);
        if (k == marker) kso_fill_circle(c, x, y, 2, true);
        px = x;
        py = y;
        if (k < steps) v = collatz_step(v);
    }

    draw_label(c, 2, 112, "n=", n);
    draw_label(c, 2, 120, "STEPS ", steps);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
