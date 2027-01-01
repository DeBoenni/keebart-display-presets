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
 *
 * Motion: the highlight box is the HERO — it travels from the previous bar
 *   with ease-in-out over 200 ms plus a 2 px sine arc (no more instant
 *   jumps), fades in through the Bayer matrix over 100 ms, and dips 1 px
 *   during the last 100 ms of each cycle (anticipation before the jump;
 *   on the 40->1 wrap it fades instead of sweeping across the chart).
 * SUPPORT stagger: the highlighted bar pops 1 px with ease-out while the
 *   previous bar settles back one frame later, and the n= label lags one
 *   frame behind the box. The right-half marker rides the trajectory with
 *   an ease-in-out sweep once per 400 ms cycle, shrinking one frame before
 *   the wrap and fading in one frame after. TEXTURE: both baselines breathe
 *   through the Bayer matrix on a 6.4 s loop; the scan line keeps a linear
 *   loop with a 100 ms-quantized period. All beats quantized to 100 ms.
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
    uint32_t t = s->now_ms;
    int idx = (int)((t / CYCLE_MS) % N_CNT);
    int t_in = (int)(t % CYCLE_MS);
    int prev_idx = (idx + (int)N_CNT - 1) % (int)N_CNT;

    for (int i = 0; i < (int)N_CNT; i++) {
        st[i] = (int)collatz_steps((uint32_t)i + 1u);
        if (st[i] > max_st) max_st = st[i];
    }

    kso_draw_text_centered(c, 32, 2, "STOP TIME", true);

    /* TEXTURE: chart baseline breathing through the Bayer matrix (6.4 s) */
    int blevel = 12 + (kso_sin32(t / 200u) * 3) / 127;   /* 9..15 */
    for (int x = CH_X0; x <= CH_X1; x++) px_fade(c, x, CH_BASE + 1, blevel);

    /* bars, one column per start value, height scaled to the tallest.
     * SUPPORT stagger: the highlighted bar pops 1 px with ease-out during
     * the first 100 ms of the cycle; the previous bar settles back one
     * frame later (follow-through). */
    for (int i = 0; i < (int)N_CNT; i++) {
        int x = CH_X0 + (i * (CH_X1 - CH_X0)) / ((int)N_CNT - 1);
        int h = (st[i] * fh) / max_st;
        if (h < 1) h = 1;
        if (i == idx && t_in < 100) {
            h += (ease_out(t_in * 256 / 100) + 128) / 256;
        } else if (i == prev_idx && t_in >= 100 && t_in < 200) {
            h += 1 - (ease_out((t_in - 100) * 256 / 100) + 128) / 256;
        }
        kso_vline(c, x, CH_BASE - h + 1, h, true);
    }

    /* HERO: the highlight box travels from the previous bar with
     * ease-in-out over 200 ms plus a 2 px sine arc, fading in through the
     * Bayer matrix over the first 100 ms. Anticipation: it dips 1 px during
     * the last 100 ms before the next jump. On the 40->1 wrap it fades in
     * place instead of sweeping across the whole chart (>32 px travel). */
    int cx_cur = CH_X0 + (idx * (CH_X1 - CH_X0)) / ((int)N_CNT - 1);
    int cx_prev = CH_X0 + (prev_idx * (CH_X1 - CH_X0)) / ((int)N_CNT - 1);
    bool wrap = (idx == 0);
    int prog = (t_in < 200) ? (t_in * 256) / 200 : 256;
    int e = ease_in_out(prog);
    int bx = wrap ? cx_cur : cx_prev + ((cx_cur - cx_prev) * e) / 256;
    int arc = wrap ? 0 : (kso_sin32((uint32_t)(prog / 8)) * 2) / 127;
    int ch = (st[idx] * fh) / max_st;
    if (ch < 1) ch = 1;
    int dip = (t_in >= (int)(CYCLE_MS - 100u)) ? 1 : 0;
    int box_y = CH_BASE - ch - 2 + dip + arc;
    int fade = (t_in < 100) ? (ease_out(t_in * 256 / 100) * 16) / 256 : 16;
    for (int yy = 0; yy < ch + 3; yy++) {
        px_fade(c, bx - 1, box_y + yy, fade);
        px_fade(c, bx + 1, box_y + yy, fade);
    }
    for (int xx = -1; xx <= 1; xx++) {
        px_fade(c, bx + xx, box_y, fade);
        px_fade(c, bx + xx, box_y + ch + 2, fade);
    }

    /* scan line sweeping the chart; linear loop (continuous ambient), period
     * quantized to 100 ms: 200 ms/px idle, 100 ms/px when typing fast */
    uint32_t period = 200u - (uint32_t)(s->wpm / 64u) * 100u;
    if (period < 100u) period = 100u;
    int sx = CH_X0 + (int)((t / period) % (uint32_t)(CH_X1 - CH_X0 + 1));
    kso_vline(c, sx, CH_TOP, CH_BASE - CH_TOP + 1, true);

    kso_draw_text(c, 2, 104, "1", true);
    kso_draw_text(c, 52, 104, "40", true);
    /* follow-through: the n= label lags one frame behind the box */
    int idx_shown = (t_in < 100) ? prev_idx : idx;
    draw_label_centered(c, 32, 112, "n=", (uint32_t)(idx_shown + 1));
    kso_draw_text_centered(c, 32, 120, "OF 40", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t n = (t / CYCLE_MS) % N_CNT + 1u;
    int t_in = (int)(t % CYCLE_MS);
    /* follow-through: the n= readout lags one frame behind the cycle */
    uint32_t n_shown = (t_in < 100 && n > 1u) ? n - 1u : n;
    uint32_t peak = n;
    uint32_t steps = collatz_run(n, &peak);
    if (peak < 1u) peak = 1u;
    int denom = steps > 0u ? (int)steps : 1;

    kso_draw_text_centered(c, 32, 2, "TRAJECTORY", true);

    /* axes with quarter ticks on the value axis */
    kso_vline(c, GR_X0, GR_TOP, GR_BASE - GR_TOP + 1, true);
    /* TEXTURE: baseline breathing through the Bayer matrix (6.4 s) */
    int blevel = 12 + (kso_sin32(t / 200u + 8u) * 3) / 127;   /* 9..15 */
    for (int x = GR_X0; x <= GR_X1; x++) px_fade(c, x, GR_BASE, blevel);
    for (int tt = 1; tt <= 3; tt++) {
        int yt = GR_BASE - (tt * (GR_BASE - GR_TOP)) / 4;
        kso_hline(c, GR_X0 - 2, yt, 2, true);
    }

    /* trajectory polyline: step index on x, value on y (autoscaled to peak).
     * HERO marker: rides the path with an ease-in-out sweep once per 400 ms
     * cycle, shrinks one frame before the wrap (anticipation) and fades in
     * through the Bayer matrix one frame after (follow-through). */
    int mprog = ease_in_out(t_in * 256 / (int)CYCLE_MS);
    uint32_t marker = (uint32_t)((steps * (uint32_t)mprog) / 256u);
    int mr = (t_in >= (int)(CYCLE_MS - 100u)) ? 1 : 2;
    int mfade = (t_in < 100) ? (ease_out(t_in * 256 / 100) * 16) / 256 : 16;
    uint32_t v = n;
    int px = GR_X0, py = GR_BASE;
    for (uint32_t k = 0u; k <= steps; k++) {
        int x = GR_X0 + (int)((k * (uint32_t)(GR_X1 - GR_X0)) / (uint32_t)denom);
        int y = GR_BASE - (int)((v * (uint32_t)(GR_BASE - GR_TOP)) / peak);
        if (k > 0u) kso_line(c, px, py, x, y, true);
        kso_px(c, x, y, true);
        if (k == marker) {
            if (mfade >= 16) kso_fill_circle(c, x, y, mr, true);
            else px_fade(c, x, y, mfade);
        }
        px = x;
        py = y;
        if (k < steps) v = collatz_step(v);
    }

    draw_label(c, 2, 112, "n=", n_shown);
    draw_label(c, 2, 120, "STEPS ", steps);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
