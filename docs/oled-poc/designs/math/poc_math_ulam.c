// Animation: always
/*
 * PoC 911 - "Ulam Spiral" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. The Ulam prime spiral is rebuilt from scratch every frame:
 * numbers 1..N are placed on a square spiral (1 in the center, legs running
 * E, N, W, S with lengths 1, 1, 2, 2, 3, 3, ...), where the reveal count
 * N grows with now_ms up to 2000. A cell lights up only when its number is
 * prime (trial division, d*d <= n); 1 gets a single pixel. Every frame is a
 * pure function of (state, now_ms) - no state is kept between frames - so
 * the harness always sees identical frames for identical input.
 *
 * Left:  the spiral itself on a 2 px pitch, primes as 2x2 blocks, with the
 *        "N nnn" reveal count along the bottom.
 * Right: closeup of one diagonal arm (the cells with gx == gy) unrolled into
 *        a horizontal row of pixels - every number 1 px tall, primes 2 px -
 *        plus PRIMES / MAX counters, a sweeping scan dot and the layer name.
 *
 * Motion: the 20 s reveal is eased — N grows with ease-out (fast start,
 *   gentle settle) instead of a linear 10 ms/number sawtooth, so the HERO
 *   spiral fills organically; the wrap is a 200 ms Bayer fade-out (ease-in)
 *   into a 200 ms materialize fade-in (ease-out). The newest 8 numbers
 *   ghost-settle through Bayer by age (follow-through landing trail).
 *   ANTICIPATION: during the last 100 ms of the cycle the newest prime block
 *   shrinks from 2x2 to a single pixel before the wrap. SUPPORT stagger:
 *   the PRIMES/MAX readouts re-reveal 100 ms apart at the cycle start and
 *   lag 100 ms behind the reveal. The scan dot sweeps with ease-in-out over
 *   6000 ms plus a 200 ms hold, retracts 1 px during the last 100 ms
 *   (anticipation), and leaves a two-dot Bayer ghost trail (follow-through).
 *   TEXTURE: the diagonal frame corners breathe through Bayer on a 6.4 s
 *   loop. All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define SPIRAL_PITCH 2
#define CENTER_X     31
#define CENTER_Y     62
#define MAX_N        2000u
#define REVEAL_MS    20000u   /* eased reveal cycle */
#define SCAN_CYCLE_MS 6200u   /* 6000 ms eased sweep + 200 ms hold */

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

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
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

/* Square-spiral cursor: grid cell of the current number plus leg state. */
typedef struct {
    int gx, gy;   /* cell of the current number; +x = E, +y = N */
    int dir;      /* 0 = E, 1 = N, 2 = W, 3 = S */
    int count;    /* steps taken inside the current leg */
    int leg;      /* legs completed so far */
    int step;     /* length of the current leg */
} spiral_t;

/* Park the cursor on number 1 at the center cell. */
static void spiral_init(spiral_t *sp) {
    sp->gx = 0; sp->gy = 0; sp->dir = 0; sp->count = 0; sp->leg = 0; sp->step = 1;
}

/* Advance the cursor to the next number of the spiral. */
static void spiral_next(spiral_t *sp) {
    switch (sp->dir) {
        case 0:  sp->gx += 1; break;
        case 1:  sp->gy += 1; break;
        case 2:  sp->gx -= 1; break;
        default: sp->gy -= 1; break;
    }
    sp->count++;
    if (sp->count >= sp->step) {
        sp->count = 0;
        sp->dir = (sp->dir + 1) & 3;
        sp->leg++;
        if ((sp->leg & 1) == 0) sp->step++;   /* leg lengths: 1,1,2,2,3,3,... */
    }
}

/* Trial-division primality for n <= 2000: probe odd d while d*d <= n. */
static bool is_prime(uint32_t n) {
    if (n < 2u) return false;
    if (n < 4u) return true;                  /* 2 and 3 */
    if ((n & 1u) == 0u) return false;
    for (uint32_t d = 3u; d * d <= n; d += 2u) {
        if (n % d == 0u) return false;
    }
    return true;
}

/* Write v as decimal into out (room for >= 11 bytes); returns the length. */
static int fmt_u32(char *out, uint32_t v) {
    char tmp[10];
    int i = 0, j = 0;
    if (v == 0u) { out[0] = '0'; out[1] = '\0'; return 1; }
    while (v > 0u) { tmp[i++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (i > 0) out[j++] = tmp[--i];
    out[j] = '\0';
    return j;
}

/* Eased reveal count at cycle time cyc (ease-out growth). */
static uint32_t n_at(uint32_t cyc) {
    return 1u + (uint32_t)(((MAX_N - 1u) *
        (uint32_t)ease_out((int)(cyc * 256u / REVEAL_MS))) / 256u);
}

/* Wrap fade: ease-out materialize over the first 200 ms, ease-in Bayer
 * fade-out over the last 200 ms of the reveal cycle. */
static int fade_at(uint32_t cyc) {
    if (cyc >= REVEAL_MS - 200u) {
        int prog = (int)((cyc - (REVEAL_MS - 200u)) * 256u / 200u);
        return 16 - (ease_in(prog) * 16) / 256;
    }
    if (cyc < 200u) return (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;
    return 16;
}

/* Age-based Bayer level for the newest 8 numbers (follow-through trail),
 * scaled by the cycle fade. */
static int age_level(uint32_t age, int fade) {
    int level = age < 8u ? 16 - (int)age : 16;
    return (level * fade) / 16;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % REVEAL_MS;
    uint32_t n_max = n_at(cyc);
    /* follow-through: the N readout lags 100 ms behind the reveal */
    uint32_t n_lag = n_at(cyc > 100u ? cyc - 100u : 0u);
    int fade = fade_at(cyc);
    /* anticipation: the newest prime block shrinks during the last 100 ms */
    bool contract = cyc >= REVEAL_MS - 100u;

    kso_draw_text_centered(c, 32, 2, "ULAM", true);

    spiral_t sp;
    spiral_init(&sp);
    for (uint32_t n = 1u; n <= n_max; n++) {
        int x = CENTER_X + sp.gx * SPIRAL_PITCH;
        int y = CENTER_Y - sp.gy * SPIRAL_PITCH;   /* +y is north = up */
        int level = age_level(n_max - n, fade);
        if (n == 1u) {
            px_fade(c, x, y, level);                  /* 1: single pixel */
        } else if (is_prime(n)) {
            if (contract && n == n_max) {
                px_fade(c, x, y, level);              /* shrunk head block */
            } else {
                px_fade(c, x, y, level);              /* prime: 2x2 block */
                px_fade(c, x + 1, y, level);
                px_fade(c, x, y + 1, level);
                px_fade(c, x + 1, y + 1, level);
            }
        }
        if (n < n_max) spiral_next(&sp);
    }

    char buf[12];
    int k = 0;
    buf[k++] = 'N'; buf[k++] = ' ';
    k += fmt_u32(buf + k, n_lag);
    kso_hline(c, 4, 108, 56, true);
    kso_draw_text_centered(c, 32, 116, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % REVEAL_MS;
    uint32_t n_max = n_at(cyc);
    uint32_t n_lag = n_at(cyc > 100u ? cyc - 100u : 0u);
    int fade = fade_at(cyc);

    kso_draw_text_centered(c, 32, 2, "DIAGONAL", true);

    /* The gx == gy arm unrolled into a row: 2 px per number, framed. */
    int base_y = 60;
    kso_round_rect(c, 1, base_y - 8, 62, 14, 3, true);
    /* TEXTURE: frame corners breathing through Bayer (6.4 s) */
    int clevel = 6 + (kso_sin32(s->now_ms / 200u) * 4) / 127;
    px_fade(c, 2, base_y - 7, clevel);
    px_fade(c, 61, base_y - 7, clevel);
    px_fade(c, 2, base_y + 5, clevel);
    px_fade(c, 61, base_y + 5, clevel);
    kso_hline(c, 2, base_y + 1, 60, true);         /* axis under the row */

    spiral_t sp;
    spiral_init(&sp);
    uint32_t primes_lag = 0;
    for (uint32_t n = 1u; n <= n_max; n++) {
        bool p = is_prime(n);
        if (p && n <= n_lag) primes_lag++;
        if (sp.gx == sp.gy) {
            int x = 32 + sp.gx * 2;
            int level = age_level(n_max - n, fade);
            px_fade(c, x, base_y, level);             /* every number: 1 px */
            if (p) px_fade(c, x, base_y - 1, level);  /* primes 2 px tall */
        }
        if (n < n_max) spiral_next(&sp);
    }

    /* Scan dot: ease-in-out sweep over 6000 ms + 200 ms hold; anticipation
     * retract during the last 100 ms; Bayer ghost trail (follow-through). */
    uint32_t cyc2 = s->now_ms % SCAN_CYCLE_MS;
    int sprog = (cyc2 < 6000u) ? (int)(cyc2 * 256u / 6000u) : 256;
    int scan = 2 + (58 * ease_in_out(sprog)) / 256;
    if (cyc2 >= SCAN_CYCLE_MS - 100u) scan -= 1;
    px_fade(c, scan - 4, base_y - 4, 4);
    px_fade(c, scan - 4, base_y + 4, 4);
    px_fade(c, scan - 2, base_y - 4, 8);
    px_fade(c, scan - 2, base_y + 4, 8);
    kso_px(c, scan, base_y - 4, true);
    kso_px(c, scan, base_y + 4, true);

    kso_hline(c, 4, 78, 56, true);
    char buf[12];
    /* SUPPORT stagger: readouts re-reveal 100 ms apart at the cycle start,
     * values lag 100 ms behind the reveal */
    if (cyc >= 100u) {
        kso_draw_text(c, 4, 86, "PRIMES", true);
        fmt_u32(buf, primes_lag);
        kso_draw_text(c, 46, 86, buf, true);
    }
    if (cyc >= 200u) {
        kso_draw_text(c, 4, 98, "MAX", true);
        fmt_u32(buf, n_lag);
        kso_draw_text(c, 34, 98, buf, true);
    }

    kso_draw_marquee_centered(c, 0, 64, 118, s->layer_name,
                              s->now_ms - s->last_press_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
