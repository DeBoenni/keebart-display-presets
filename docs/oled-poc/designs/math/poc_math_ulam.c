// Animation: always
/*
 * PoC 911 - "Ulam Spiral" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode. The Ulam prime spiral is rebuilt from scratch every frame:
 * numbers 1..N are placed on a square spiral (1 in the center, legs running
 * E, N, W, S with lengths 1, 1, 2, 2, 3, 3, ...), where the reveal count
 * N = (now_ms/10) % 2000 drives the growth. A cell lights up only when its
 * number is prime (trial division, d*d <= n); 1 gets a single pixel. Every
 * frame is a pure function of (state, now_ms) - no state is kept between
 * frames - so the harness always sees identical frames for identical input.
 *
 * Left:  the spiral itself on a 2 px pitch, primes as 2x2 blocks, with the
 *        "N nnn" reveal count along the bottom.
 * Right: closeup of one diagonal arm (the cells with gx == gy) unrolled into
 *        a horizontal row of pixels - every number 1 px tall, primes 2 px -
 *        plus PRIMES / MAX counters, a sweeping scan dot and the layer name.
 */
#include "oled_canvas.h"

#define SPIRAL_PITCH 2
#define CENTER_X     31
#define CENTER_Y     62
#define MAX_N        2000u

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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n_max = (s->now_ms / 10u) % MAX_N;
    if (n_max < 1u) n_max = 1u;               /* keep the center 1 visible */

    kso_draw_text_centered(c, 32, 2, "ULAM", true);

    spiral_t sp;
    spiral_init(&sp);
    for (uint32_t n = 1u; n <= n_max; n++) {
        int x = CENTER_X + sp.gx * SPIRAL_PITCH;
        int y = CENTER_Y - sp.gy * SPIRAL_PITCH;   /* +y is north = up */
        if (n == 1u) {
            kso_px(c, x, y, true);                  /* 1: single pixel */
        } else if (is_prime(n)) {
            kso_fill_rect(c, x, y, 2, 2, true);     /* prime: 2x2 block */
        }
        if (n < n_max) spiral_next(&sp);
    }

    char buf[12];
    int k = 0;
    buf[k++] = 'N'; buf[k++] = ' ';
    k += fmt_u32(buf + k, n_max);
    kso_hline(c, 4, 108, 56, true);
    kso_draw_text_centered(c, 32, 116, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n_max = (s->now_ms / 10u) % MAX_N;
    if (n_max < 1u) n_max = 1u;

    kso_draw_text_centered(c, 32, 2, "DIAGONAL", true);

    /* The gx == gy arm unrolled into a row: 2 px per number, framed. */
    int base_y = 60;
    kso_round_rect(c, 1, base_y - 8, 62, 14, 3, true);
    kso_hline(c, 2, base_y + 1, 60, true);         /* axis under the row */

    spiral_t sp;
    spiral_init(&sp);
    uint32_t primes = 0;
    for (uint32_t n = 1u; n <= n_max; n++) {
        bool p = is_prime(n);
        if (p) primes++;
        if (sp.gx == sp.gy) {
            int x = 32 + sp.gx * 2;
            kso_px(c, x, base_y, true);             /* every number: 1 px ... */
            if (p) kso_px(c, x, base_y - 1, true);/* ... primes 2 px tall */
        }
        if (n < n_max) spiral_next(&sp);
    }

    /* Scan dot sweeping the row, one column per 100 ms. */
    int scan = 2 + (int)((s->now_ms / 100u) % 60u);
    kso_px(c, scan, base_y - 4, true);
    kso_px(c, scan, base_y + 4, true);

    kso_hline(c, 4, 78, 56, true);
    kso_draw_text(c, 4, 86, "PRIMES", true);
    char buf[12];
    fmt_u32(buf, primes);
    kso_draw_text(c, 46, 86, buf, true);
    kso_draw_text(c, 4, 98, "MAX", true);
    fmt_u32(buf, n_max);
    kso_draw_text(c, 34, 98, buf, true);

    kso_draw_marquee_centered(c, 0, 64, 118, s->layer_name,
                              s->now_ms - s->last_press_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
