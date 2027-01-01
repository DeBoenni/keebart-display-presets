// Animation: always
/*
 * PoC 12 — "Invaders March" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a self-playing Space Invaders micro-game split over both
 * halves. Two rows of six invaders march side to side on the left half and
 * drop a rank at each edge while bombs fall; the right half is the player
 * gun, which sweeps on its own, fires bolts upward, and scores a hit (one
 * invader erased from the formation) per bolt that reaches the top.
 * Simulation state lives in statics and only advances when now_ms moves
 * strictly forward, so repeated calls with the same now_ms render the
 * identical frame. wpm only sets the march tempo, never the layout.
 *
 * Left:  two marching invader rows (two leg frames), falling bombs, wave
 *        counter, ground line.
 * Right: player ship, rising bolts, big WPM readout, hit counter.
 *
 * Motion: sub-tick render interpolation eases every march step into place
 *   (ease_out) and drops each rank with gravity (ease_in) instead of
 *   teleporting on the sim tick. Hero = marching formation, support =
 *   ship sweep + bolts, texture = Bayer-dithered run-light pulse on the
 *   100 ms grid. Sim step quantized to 100 ms multiples (100..300 ms).
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (march steps, drops). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]; accelerate away (gravity falls). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define INV_COLS   6
#define INV_ROWS   2
#define INV_PITCH  9
#define INV_FX_MAX 8
#define BOMB_MAX   3
#define BOLT_MAX   3

/* Two 8x6 invader sprites per row (crab top, squid bottom), two leg frames. */
static const uint8_t SPRITES[INV_ROWS][2][6] = {
    {
        {0x18, 0x3C, 0x7E, 0x5A, 0x3C, 0x42},
        {0x18, 0x3C, 0x7E, 0xBB, 0x3C, 0x24}
    },
    {
        {0x18, 0x7E, 0xDB, 0xFF, 0x24, 0x42},
        {0x18, 0x7E, 0xDB, 0x7E, 0xA5, 0x00}
    }
};

static uint8_t  inv_alive[INV_ROWS][INV_COLS];
static int      inv_fx, inv_fy, inv_dir;
static int      bomb_x[BOMB_MAX], bomb_y[BOMB_MAX];
static uint8_t  bomb_on[BOMB_MAX];
static int      bolt_x[BOLT_MAX], bolt_y[BOLT_MAX];
static uint8_t  bolt_on[BOLT_MAX];
static int      ship_x;
static uint32_t hits, wave, sim_step, sim_last, rng;
static uint8_t  sim_init;
/* motion: previous formation offset + step timing for sub-tick easing */
static int      prev_fx, prev_fy;
static int      last_was_drop;
static uint32_t last_step_ms;

static uint32_t rng_next(void) {
    rng = rng * 1103515245u + 12345u;
    return rng;
}

static void refill_formation(void) {
    for (int r = 0; r < INV_ROWS; r++)
        for (int q = 0; q < INV_COLS; q++) inv_alive[r][q] = 1;
    inv_fx = 0;
    inv_fy = 0;
    inv_dir = 1;
}

/* A bolt that reaches the top erases one random live invader. */
static void kill_one_invader(void) {
    int alive_n = 0;
    for (int r = 0; r < INV_ROWS; r++)
        for (int q = 0; q < INV_COLS; q++)
            if (inv_alive[r][q]) alive_n++;
    if (alive_n == 0) return;
    uint32_t pick = (rng_next() >> 8) % (uint32_t)alive_n;
    for (int r = 0; r < INV_ROWS; r++) {
        for (int q = 0; q < INV_COLS; q++) {
            if (!inv_alive[r][q]) continue;
            if (pick == 0u) {
                inv_alive[r][q] = 0;
                if (alive_n == 1) { wave++; refill_formation(); }
                return;
            }
            pick--;
        }
    }
}

static void spawn_bomb(void) {
    for (int i = 0; i < BOMB_MAX; i++) {
        if (bomb_on[i]) continue;
        int q = (int)((rng_next() >> 12) % (uint32_t)INV_COLS);
        int r = inv_alive[INV_ROWS - 1][q] ? INV_ROWS - 1 : 0;
        if (!inv_alive[r][q]) return;
        bomb_on[i] = 1;
        bomb_x[i] = 2 + inv_fx + q * INV_PITCH + 4;
        bomb_y[i] = 18 + inv_fy + r * 10 + 6;
        return;
    }
}

static void sim_step_one(void) {
    sim_step++;
    prev_fx = inv_fx;
    prev_fy = inv_fy;
    last_was_drop = 0;
    /* march: step sideways, drop a rank and reverse at an edge */
    int nfx = inv_fx + inv_dir * 2;
    if (nfx < 0 || nfx > INV_FX_MAX) {
        inv_dir = -inv_dir;
        inv_fy += 6;
        last_was_drop = 1;
    } else {
        inv_fx = nfx;
    }
    /* self-playing gun sweeps on a sine of the step counter */
    ship_x = 32 + (kso_sin32(sim_step * 5u) * 20) / 127;
    if (((rng_next() >> 16) % 14u) == 0u) {
        for (int i = 0; i < BOLT_MAX; i++) {
            if (!bolt_on[i]) {
                bolt_on[i] = 1;
                bolt_x[i] = ship_x;
                bolt_y[i] = 100;
                break;
            }
        }
    }
    for (int i = 0; i < BOLT_MAX; i++) {
        if (!bolt_on[i]) continue;
        bolt_y[i] -= 3;
        if (bolt_y[i] <= 26) {
            bolt_on[i] = 0;
            hits++;
            kill_one_invader();
        }
    }
    if (((rng_next() >> 20) % 5u) == 0u) spawn_bomb();
    for (int i = 0; i < BOMB_MAX; i++) {
        if (!bomb_on[i]) continue;
        bomb_y[i] += 3;
        if (bomb_y[i] > 116) bomb_on[i] = 0;
    }
    if (inv_fy > 78) { wave++; refill_formation(); }
}

/* Advance the simulation only when the clock moved strictly forward. */
static void sim_advance(const kso_state_t *s) {
    if (!sim_init) {
        sim_init = 1;
        rng = 0x9E3779B9u;
        ship_x = 32;
        refill_formation();
    }
    if (s->now_ms <= sim_last) return;
    uint32_t step_ms = 300u - (uint32_t)s->wpm * 2u;
    if (step_ms < 90u) step_ms = 90u;
    uint32_t steps = (s->now_ms - sim_last) / step_ms;
    if (steps > 512u) steps = 512u;   /* bound catch-up work; 512 ticks cover 46 s+ */
    for (uint32_t i = 0; i < steps; i++) sim_step_one();
    sim_last += steps * step_ms;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* 5x7 glyphs scaled 2x for the WPM readout. */
static void draw_big2(kso_canvas_t *c, int x, int y, const char *t) {
    for (; *t; t++, x += 12) {
        unsigned char u = (unsigned char)*t;
        if (u < 32u || u > 126u) u = (unsigned char)'?';
        const uint8_t *g = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((g[col] & (uint8_t)(1u << row)) != 0u)
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* Run light: Bayer-dithered breathing pulse on the 100 ms grid (texture). */
static void run_light(kso_canvas_t *c, uint32_t now_ms) {
    int lvl = 8 + kso_sin32(now_ms / 100u) * 8 / 127;   /* 0..16 */
    kso_rect(c, 58, 117, 4, 4, true);
    for (int j = 1; j < 3; j++)
        for (int i = 1; i < 3; i++)
            dither_px(c, 58 + i, 117 + j, lvl);
}

/* Sub-tick render fraction (0..256) since the last whole sim step. */
static int sim_frac(const kso_state_t *s) {
    if (last_step_ms == 0u) return 256;
    uint32_t el = s->now_ms - sim_last;
    if (el >= last_step_ms) return 256;
    return (int)(el * 256u / last_step_ms);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    sim_advance(s);
    kso_draw_text_centered(c, 32, 2, "INVADERS", true);

    int frame = (int)((sim_step >> 1) & 1u);
    /* sub-tick easing: march steps decelerate into place (ease_out),
       rank drops accelerate down with gravity (ease_in) */
    int fr = sim_frac(s);
    int fx_render = inv_fx, fy_render = inv_fy;
    if (last_was_drop) fy_render = prev_fy + 6 * ease_in(fr) / 256;
    else               fx_render = prev_fx + (inv_fx - prev_fx) * ease_out(fr) / 256;
    int base_x = 2 + fx_render;
    int base_y = 14 + fy_render;
    for (int r = 0; r < INV_ROWS; r++) {
        for (int q = 0; q < INV_COLS; q++) {
            if (!inv_alive[r][q]) continue;
            kso_blit_mask(c, base_x + q * INV_PITCH, base_y + r * 10, 8, 6,
                          SPRITES[r][frame], true);
        }
    }

    for (int i = 0; i < BOMB_MAX; i++) {
        if (!bomb_on[i]) continue;
        kso_vline(c, bomb_x[i], bomb_y[i], 4, true);
        kso_px(c, bomb_x[i] - 1, bomb_y[i] + 1, true);
        kso_px(c, bomb_x[i] + 1, bomb_y[i] + 2, true);
    }

    kso_hline(c, 0, 124, 64, true);
    kso_draw_text(c, 2, 117, "WAVE", true);
    draw_u32(c, 32, 117, wave + 1u);
    run_light(c, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    sim_advance(s);

    kso_draw_text_centered(c, 32, 2, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    draw_big2(c, 15, 12, n);

    for (int i = 0; i < BOLT_MAX; i++) {
        if (!bolt_on[i]) continue;
        kso_vline(c, bolt_x[i], bolt_y[i], 5, true);
        kso_px(c, bolt_x[i] - 1, bolt_y[i] + 2, true);
        kso_px(c, bolt_x[i] + 1, bolt_y[i] + 3, true);
    }

    /* player ship: barrel, base, ground skid */
    int sx = ship_x;
    kso_fill_rect(c, sx - 1, 104, 3, 7, true);
    kso_fill_rect(c, sx - 5, 110, 11, 4, true);
    kso_hline(c, sx - 6, 114, 13, true);
    kso_px(c, sx - 4, 109, true);
    kso_px(c, sx + 4, 109, true);

    kso_hline(c, 0, 124, 64, true);
    kso_draw_text(c, 2, 117, "HITS", true);
    draw_u32(c, 32, 117, hits);
    run_light(c, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
