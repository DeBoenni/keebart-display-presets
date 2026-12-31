// Animation: always
/*
 * PoC 906 - "Phyllotaxis" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a sunflower seed head grown from the golden angle, pure
 * integer math on now_ms. Seed i sits at angle i * 137.5 deg, kept as 98/256
 * of a turn in a 256-step accumulator and mapped onto the 32-step sine table
 * by linear interpolation, at radius c*sqrt(i) from an integer-sqrt loop.
 * The seed count N grows with now_ms up to 350 then wraps, and the whole
 * head rotates slowly, so every frame is a pure function of (state, now_ms).
 *
 * Left:  full head, seeds i = 0..N-1 in a 64x100 field (stretched 3:2
 *        vertically to fill it), the newest few seeds drawn as fat dots,
 *        plus an N/350 progress bar at the bottom.
 * Right: zoomed inner region (about 3x bigger c, outer seeds clipped away),
 *        center cross, a WPM bar under the title, and the readouts "N=.."
 *        and "137.5" (the golden angle in degrees).
 */
#include "oled_canvas.h"

#define GOLDEN_256 98u     /* golden angle 137.5 deg = 98/256 of a turn */
#define QUARTER_256 64u    /* +64/256 turn = 90 deg, turns sin into cos */
#define N_MAX 350u         /* seed count wraps after this many seeds */
#define N_STEP_MS 30u      /* ms per new seed */
#define ROT_MS 20u         /* ms per 1/256 turn of head rotation */

/* 256-step sine: linear interpolation between two 32-step table entries. */
static int sin256(uint32_t a) {
    uint32_t p = (a >> 3) & 31u;
    int f = (int)(a & 7u);
    int s0 = kso_sin32(p);
    int s1 = kso_sin32(p + 1u);
    return (s0 * (8 - f) + s1 * f) / 8;
}

/* floor(sqrt(n)) by the bitwise method; n stays small (<= 4*N_MAX). */
static int isqrt32(uint32_t n) {
    uint32_t res = 0u;
    uint32_t bit = 1u << 30;
    while (bit > n) bit >>= 2;
    while (bit != 0u) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (int)res;
}

/* Unsigned decimal, right-aligned at (x, y). */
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

/* Seed count grows with time, wraps at N_MAX. */
static uint32_t seed_count(uint32_t now_ms) {
    return 1u + (now_ms / N_STEP_MS) % N_MAX;
}

/*
 * Draw the seed head centered at (cx, cy). Radius r = c*sqrt(i) with
 * c = cnum/cden * 2 via t = isqrt(4*i) ~= 2*sqrt(i). `stretch` scales the
 * y axis by 3/2 to fill a taller field; `all_fat` draws every seed as a
 * 3x3 dot, otherwise only the newest few are fat and the rest are pixels.
 */
static void seed_head(kso_canvas_t *c, uint32_t now_ms, int cx, int cy,
                      int cnum, int cden, bool stretch, bool all_fat) {
    uint32_t n = seed_count(now_ms);
    uint32_t rot = now_ms / ROT_MS;          /* 256-step rotation phase */
    for (uint32_t i = 0u; i < n; i++) {
        int t = isqrt32(4u * i);             /* ~= 2*sqrt(i) */
        int r = (t * cnum) / cden;
        uint32_t a = i * GOLDEN_256 + rot;   /* 98/256 turn per seed */
        int sn = sin256(a);
        int co = sin256(a + QUARTER_256);
        int x = cx + (r * sn) / 127;
        int y = stretch ? cy - (r * co * 3) / 254 : cy - (r * co) / 127;
        if (all_fat || (n - 1u - i) < 6u) kso_fill_circle(c, x, y, 1, true);
        else kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n = seed_count(s->now_ms);
    kso_draw_text_centered(c, 32, 2, "PHYLLO", true);
    kso_rect(c, 1, 10, 62, 100, true);
    seed_head(c, s->now_ms, 32, 59, 13, 16, true, false);  /* c = 13/8 */
    kso_draw_text_centered(c, 32, 112, "SEEDS", true);
    kso_rect(c, 6, 121, 52, 5, true);
    int w = (int)((n * 50u) / N_MAX);      /* progress bar = N / N_MAX */
    if (w > 0) kso_fill_rect(c, 7, 122, w, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n = seed_count(s->now_ms);
    kso_draw_text_centered(c, 32, 2, "ZOOM", true);
    int wb = (int)((uint32_t)s->wpm * 56u / 256u);  /* typing-intensity bar */
    if (wb > 0) kso_fill_rect(c, 4, 10, wb, 3, true);
    kso_rect(c, 1, 16, 62, 90, true);
    kso_hline(c, 28, 61, 9, true);        /* center cross */
    kso_vline(c, 32, 57, 9, true);
    seed_head(c, s->now_ms, 32, 61, 5, 2, false, true);  /* c = 5: zoom */
    kso_hline(c, 2, 109, 60, true);
    kso_draw_text(c, 4, 112, "N=", true);
    draw_u32(c, 16, 112, n);
    kso_draw_text(c, 4, 120, "137.5", true);
    kso_draw_text(c, 38, 120, "DEG", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
