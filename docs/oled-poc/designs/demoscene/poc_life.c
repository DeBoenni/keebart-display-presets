// Animation: balanced
/*
 * PoC — "Conway's Life" (OLED 64x128, Sofle Choc Pro).
 *
 * Conway's Game of Life on a 32x64 torus, one cell = 2x2 px, so the colony
 * covers the whole canvas. Balanced cadence: one generation every 200 ms,
 * or every 100 ms while typing above 60 WPM (both quantized to 100 ms).
 * The world lives in three bit-packed 256-byte static buffers and is a pure
 * function of (state, now_ms): it is reseeded from a hash of now_ms at every
 * 30 s window, on a now_ms back-jump, after a > 5 s gap (sleep / wake) and
 * after 8 stagnant generations, then evolved to the generation implied by
 * now_ms. A reseed never simulates more than one window (<= 299 generations),
 * and warm and cold renders of the same instant always agree.
 *
 * Left:  grid + LIFE banner + generation counter.
 *         Seed: R-pentomino, two gliders, plus a few cells hashed from the
 *         press counters and now_ms.
 * Right: grid + population bar (live cells vs 200) + WPM readout.
 *         Seed: an acorn plus a different hashed scatter.
 *
 * Motion: the generation step is the beat. Hero: the colony itself.
 * Support: generation counter, population bar. Texture: none (restraint —
 * the grid is the show). Births fade in over one generation interval via
 * Bayer dither (eased entrance — the reseed "clear" is the counter-move
 * before new life appears), deaths leave a dithered ghost that lingers one
 * generation and fades (follow-through), and the population bar eases from
 * the previous value with ease-out over the interval instead of jumping.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define LIFE_COLS        32
#define LIFE_ROWS        64
#define LIFE_BYTES       (LIFE_COLS * LIFE_ROWS / 8)  /* 256, bit-packed */
#define LIFE_WINDOW_MS   30000u   /* fresh lineage every 30 s */
#define LIFE_STAGNANT_MAX 8u      /* frozen population for 8 steps -> reseed */

static uint8_t life_cur[LIFE_BYTES];      /* current generation */
static uint8_t life_next[LIFE_BYTES];     /* scratch while stepping */
static uint8_t life_prev[LIFE_BYTES];     /* previous generation (ghosts) */
static uint32_t life_window = 0xFFFFFFFFu; /* window start of the lineage */
static uint32_t life_last_step;           /* now_ms when a generation last applied */
static uint16_t life_steps;               /* generations since the window seed */
static uint16_t life_pop;                 /* live cells in life_cur */
static uint16_t life_prev_pop;            /* live cells one generation ago */
static uint8_t life_stagnant;             /* consecutive same-population steps */
static uint8_t life_attempt;             /* reseed variant inside the window */

/* Three-input FNV-style mix: deterministic scatter positions. */
static uint32_t life_hash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t h = 2166136261u;
    h = (h ^ a) * 16777619u;
    h = (h ^ b) * 16777619u;
    h = (h ^ c) * 16777619u;
    return h ^ (h >> 15);
}

/* Torus access; rows are 4 bytes of 32 bits, mask-wrapped on both axes. */
static bool life_get(const uint8_t *w, int r, int c) {
    r &= LIFE_ROWS - 1;
    c &= LIFE_COLS - 1;
    return (w[r * (LIFE_COLS / 8) + (c >> 3)] & (uint8_t)(1u << (c & 7))) != 0;
}

static void life_set(int r, int c) {
    r &= LIFE_ROWS - 1;
    c &= LIFE_COLS - 1;
    life_cur[r * (LIFE_COLS / 8) + (c >> 3)] |= (uint8_t)(1u << (c & 7));
}

static uint16_t life_population(void) {
    uint16_t n = 0;
    for (int i = 0; i < LIFE_BYTES; i++)
        for (uint8_t b = life_cur[i]; b != 0; b >>= 1) n = (uint16_t)(n + (b & 1u));
    return n;
}

/* Clear the world, plant this half's seed, scatter hashed extra cells.
 * The previous-generation buffer is cleared too, so a reseed reads as an
 * eased entrance: every cell is "born" and fades in over one interval. */
static uint16_t life_seed(uint32_t win, uint8_t attempt, const kso_state_t *s) {
    memset(life_cur, 0, (size_t)LIFE_BYTES);
    memset(life_prev, 0, (size_t)LIFE_BYTES);
    life_prev_pop = 0;
    if (s->is_left) {
        life_set(10, 5); life_set(10, 6);                       /* R-pentomino */
        life_set(11, 4); life_set(11, 5); life_set(12, 5);
        life_set(8, 21); life_set(9, 22);                        /* glider SE */
        life_set(10, 20); life_set(10, 21); life_set(10, 22);
        life_set(30, 25); life_set(31, 24);                      /* glider SW */
        life_set(32, 24); life_set(32, 25); life_set(32, 26);
    } else {
        life_set(24, 13); life_set(25, 15);                     /* acorn */
        life_set(26, 12); life_set(26, 13);
        life_set(26, 16); life_set(26, 17); life_set(26, 18);
    }
    /* a few live cells hashed from the press counters + now_ms lineage */
    uint32_t pr = s->left_presses * 2654435761u + s->right_presses * 40503u + 7u;
    for (int i = 0; i < 12; i++) {
        uint32_t h = life_hash(win + (uint32_t)i * 7919u,
                               pr + (uint32_t)attempt * 613u,
                               s->is_left ? 0xA5A5u : 0x3C3Cu);
        life_set((int)((h >> 6) & 63u), (int)(h & 31u));
    }
    return life_population();
}

/* One generation on the torus; reseed when the population froze 8 steps. */
static void life_generation(uint32_t win, const kso_state_t *s) {
    uint16_t pop = 0;
    for (int r = 0; r < LIFE_ROWS; r++) {
        for (int c = 0; c < LIFE_COLS; c++) {
            int n = 0;
            for (int dr = -1; dr <= 1; dr++)
                for (int dc = -1; dc <= 1; dc++)
                    if (dr != 0 || dc != 0)
                        n += life_get(life_cur, r + dr, c + dc) ? 1 : 0;
            int idx = r * (LIFE_COLS / 8) + (c >> 3);
            uint8_t mask = (uint8_t)(1u << (c & 7));
            bool live = (life_cur[idx] & mask) != 0 ? (n == 2 || n == 3) : (n == 3);
            if (live) { life_next[idx] |= mask; pop++; }
            else { life_next[idx] &= (uint8_t)~mask; }
        }
    }
    memcpy(life_prev, life_cur, (size_t)LIFE_BYTES);   /* keep for ghosts */
    life_prev_pop = life_pop;
    memcpy(life_cur, life_next, (size_t)LIFE_BYTES);
    if (pop == life_pop) life_stagnant = (uint8_t)(life_stagnant + 1u);
    else life_stagnant = 0;
    life_pop = pop;
    if (life_stagnant >= LIFE_STAGNANT_MAX) {
        life_attempt++;
        life_pop = life_seed(win, life_attempt, s);
        life_stagnant = 0;
    }
}

/* Generation cadence, quantized to 100 ms. */
static uint32_t life_interval(const kso_state_t *s) {
    return s->wpm > 60u ? 100u : 200u;
}

/* Bring the world to the generation implied by now_ms. */
static void life_advance(const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t win = now - now % LIFE_WINDOW_MS;
    uint32_t interval = life_interval(s);
    uint32_t target = (now - win) / interval;  /* <= 299 generations */
    if (life_window != win ||              /* cold start, window roll, far jump */
        now < life_last_step ||            /* clock jumped back */
        now - life_last_step > 5000u ||    /* woke up: reseed, do not catch up */
        target < (uint32_t)life_steps) {   /* cadence slowed: replay instead */
        life_window = win;
        life_steps = 0;
        life_attempt = 0;
        life_stagnant = 0;
        life_pop = life_seed(win, 0, s);
        life_last_step = win;
    }
    while ((uint32_t)life_steps < target) {
        life_generation(win, s);
        life_steps++;
        life_last_step = now;
    }
}

/* Dithered 2x2 cell block at Bayer density `level`. */
static void life_block_d(kso_canvas_t *c, int col, int r, int level) {
    for (int dy = 0; dy < 2; dy++)
        for (int dx = 0; dx < 2; dx++)
            kmo_plot(c, col * 2 + dx, r * 2 + dy, level);
}

/* Lit cells as 2x2 blocks; the grid spans the full 64x128 canvas.
 * Births fade in via Bayer over the generation interval; deaths leave a
 * dithered ghost that lingers one generation (follow-through). */
static void life_draw_grid(kso_canvas_t *c, uint32_t gen_phase, uint32_t interval) {
    for (int r = 0; r < LIFE_ROWS; r++) {
        for (int col = 0; col < LIFE_COLS; col++) {
            bool cur = life_get(life_cur, r, col);
            bool prev = life_get(life_prev, r, col);
            if (cur && prev) {
                kso_fill_rect(c, col * 2, r * 2, 2, 2, true);
            } else if (cur) {
                int level = 4 + (int)(gen_phase * 12u / interval);
                life_block_d(c, col, r, level);
            } else if (prev) {
                int level = 12 - (int)(gen_phase * 8u / interval);
                life_block_d(c, col, r, level);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    life_advance(s);
    uint32_t now = s->now_ms;
    uint32_t win = now - now % LIFE_WINDOW_MS;
    uint32_t interval = life_interval(s);
    life_draw_grid(c, (now - win) % interval, interval);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 2, "LIFE", true);
    kso_fill_rect(c, 0, 116, 64, 12, false);
    kso_hline(c, 0, 115, 64, true);
    char gen[8] = {
        'G', 'E', 'N', ' ',
        (char)('0' + (life_steps / 100u) % 10u),
        (char)('0' + (life_steps / 10u) % 10u),
        (char)('0' + life_steps % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 118, gen, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    life_advance(s);
    uint32_t now = s->now_ms;
    uint32_t win = now - now % LIFE_WINDOW_MS;
    uint32_t interval = life_interval(s);
    uint32_t gen_phase = (now - win) % interval;
    life_draw_grid(c, gen_phase, interval);
    kso_fill_rect(c, 0, 114, 64, 14, false);
    kso_hline(c, 0, 113, 64, true);
    kso_rect(c, 1, 117, 24, 9, true);          /* population vs 200 */
    /* Ease the bar from the previous population with ease-out over the
     * generation interval instead of jumping between values. */
    int fill_cur = (int)life_pop * 11 / 100;
    int fill_prev = (int)life_prev_pop * 11 / 100;
    if (fill_cur > 22) fill_cur = 22;
    if (fill_prev > 22) fill_prev = 22;
    int fill = fill_prev + (fill_cur - fill_prev) * kmo_ease_out(gen_phase, interval) / 1000;
    if (fill < 0) fill = 0;
    if (fill > 22) fill = 22;
    if (fill == 0 && life_pop > 0) fill = 1;
    if (fill > 0) kso_fill_rect(c, 2, 118, fill, 7, true);
    kso_draw_text(c, 28, 117, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 46, 117, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
