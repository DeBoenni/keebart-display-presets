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
 *
 * Motion: the 12 s cycle is choreographed — seeds grow with ease-out over
 *   11600 ms (fast start, gentle settle), hold 200 ms, then fade out through
 *   the Bayer matrix with ease-in over 200 ms before regrowing (materialize
 *   fade-in over the first 200 ms). The newest 8 seeds ghost-settle through
 *   Bayer by age (FOLLOW-THROUGH landing trail). ANTICIPATION: during the
 *   last 100 ms of the cycle the whole head contracts ~1 px (radius scale
 *   255/256) before the wrap. SUPPORT stagger: the right-half readouts
 *   re-reveal 100 ms apart at the cycle start (N= at +200 ms, 137.5 at
 *   +300 ms) and the N value lags 100 ms. TEXTURE: frame corners and the
 *   center cross breathe through Bayer on a 6.4 s loop; the WPM bar gets a
 *   Bayer soft edge. The head rotation keeps its linear loop (one turn per
 *   6400 ms, continuous ambient). All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define GOLDEN_256 98u     /* golden angle 137.5 deg = 98/256 of a turn */
#define QUARTER_256 64u    /* +64/256 turn = 90 deg, turns sin into cos */
#define N_MAX 350u         /* seed count wraps after this many seeds */
#define GROW_MS 11600u     /* eased growth phase */
#define CYCLE_MS 12000u    /* grow + 200 ms hold + 200 ms fade */
#define FADE_START 11800u
#define ROT_MS 25u         /* ms per 1/256 turn of head rotation (6400 ms) */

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

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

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

/* Eased seed count at cycle time cyc (ease-out growth over GROW_MS). */
static uint32_t n_at(uint32_t cyc) {
    uint32_t g = cyc > GROW_MS ? GROW_MS : cyc;
    return 1u + (uint32_t)(((N_MAX - 1u) *
        (uint32_t)ease_out((int)(g * 256u / GROW_MS))) / 256u);
}

/* Cycle fade: ease-out materialize over the first 200 ms, ease-in Bayer
 * fade-out over the last 200 ms. */
static int fade_at(uint32_t cyc) {
    if (cyc >= FADE_START) {
        return 16 - (ease_in((int)((cyc - FADE_START) * 256u / 200u)) * 16) / 256;
    }
    if (cyc < 200u) return (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    return 16;
}

/*
 * Draw the seed head centered at (cx, cy). Radius r = c*sqrt(i) with
 * c = cnum/cden * 2 via t = isqrt(4*i) ~= 2*sqrt(i). `stretch` scales the
 * y axis by 3/2 to fill a taller field; `all_fat` draws every seed as a
 * fat dot. The newest 8 seeds ghost-settle through Bayer by age
 * (follow-through); `fade` dithers the whole head; `rscale` (256 normal,
 * 255 contracted) carries the wrap anticipation.
 */
static void seed_head(kso_canvas_t *c, uint32_t now_ms, uint32_t n, int fade,
                      int rscale, int cx, int cy,
                      int cnum, int cden, bool stretch, bool all_fat) {
    uint32_t rot = now_ms / ROT_MS;          /* 256-step rotation phase */
    for (uint32_t i = 0u; i < n; i++) {
        int t = isqrt32(4u * i);             /* ~= 2*sqrt(i) */
        int r = (t * cnum) / cden;
        r = (r * rscale) / 256;
        uint32_t a = i * GOLDEN_256 + rot;   /* 98/256 turn per seed */
        int sn = sin256(a);
        int co = sin256(a + QUARTER_256);
        int x = cx + (r * sn) / 127;
        int y = stretch ? cy - (r * co * 3) / 254 : cy - (r * co) / 127;
        uint32_t age = n - 1u - i;
        int level = (age < 8u ? 16 - (int)age : 16) * fade / 16;
        px_fade(c, x, y, level);
        if (all_fat || age < 6u) {
            /* fat dot, edges one dither step dimmer (settle) */
            int el = level > 4 ? level - 4 : level;
            px_fade(c, x + 1, y, el);
            px_fade(c, x - 1, y, el);
            px_fade(c, x, y + 1, el);
            px_fade(c, x, y - 1, el);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    uint32_t n = n_at(cyc);
    int fade = fade_at(cyc);
    /* anticipation: head contracts ~1 px during the last 100 ms */
    int rscale = (cyc >= CYCLE_MS - 100u) ? 255 : 256;

    kso_draw_text_centered(c, 32, 2, "PHYLLO", true);
    kso_rect(c, 1, 10, 62, 100, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    px_fade(c, 1, 10, clevel);
    px_fade(c, 62, 10, clevel);
    px_fade(c, 1, 109, clevel);
    px_fade(c, 62, 109, clevel);
    seed_head(c, s->now_ms, n, fade, rscale, 32, 59, 13, 16, true, false);
    kso_draw_text_centered(c, 32, 112, "SEEDS", true);
    kso_rect(c, 6, 121, 52, 5, true);
    int w = (int)((n * 50u) / N_MAX);      /* progress bar = N / N_MAX */
    if (w > 0) kso_fill_rect(c, 7, 122, w, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CYCLE_MS;
    uint32_t n = n_at(cyc);
    /* follow-through: the N readout lags 100 ms behind the growth */
    uint32_t n_lag = n_at(cyc > 100u ? cyc - 100u : 0u);
    int fade = fade_at(cyc);
    int rscale = (cyc >= CYCLE_MS - 100u) ? 255 : 256;

    kso_draw_text_centered(c, 32, 2, "ZOOM", true);
    /* typing-intensity bar with a Bayer soft edge (4 px gradient) */
    int wb = (int)((uint32_t)s->wpm * 56u / 256u);
    if (wb > 0) {
        int solid = wb > 4 ? wb - 4 : wb;
        if (solid > 0) kso_fill_rect(c, 4, 10, solid, 3, true);
        for (int i = 0; i < wb - solid; i++) {
            int lvl = 12 - i * 3;               /* 12, 9, 6, 3 */
            for (int yy = 0; yy < 3; yy++) px_fade(c, 4 + solid + i, 10 + yy, lvl);
        }
    }
    kso_rect(c, 1, 16, 62, 90, true);
    /* TEXTURE: center cross breathing through Bayer (6.4 s) */
    int xlevel = 10 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;
    for (int x = 28; x < 37; x++) px_fade(c, x, 61, xlevel);
    for (int y = 57; y < 66; y++) px_fade(c, 32, y, xlevel);
    seed_head(c, s->now_ms, n, fade, rscale, 32, 61, 5, 2, false, true);
    kso_hline(c, 2, 109, 60, true);
    /* SUPPORT stagger: readouts re-reveal 100 ms apart at the cycle start */
    if (cyc >= 200u) {
        kso_draw_text(c, 4, 112, "N=", true);
        draw_u32(c, 16, 112, n_lag);
    }
    if (cyc >= 300u) {
        kso_draw_text(c, 4, 120, "137.5", true);
        kso_draw_text(c, 38, 120, "DEG", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
