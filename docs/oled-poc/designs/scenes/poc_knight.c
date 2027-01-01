// Animation: always
/*
 * PoC 219 — "Knight's Tour" (OLED 64x128, Sofle Choc Pro).
 *
 * A self-playing knight's tour on an 8x8 board with 8 px cells, solved with
 * the Warnsdorff heuristic (always move to the square with the fewest onward
 * moves; ties broken by lowest cell index, so the tour is deterministic).
 * The game lives in one static sim struct that only ever advances inside the
 * strictly-greater-now_ms guard in advance(); when a call jumps further than
 * PERIOD ticks (fresh boot, preview harness) the epoch is re-simulated from
 * scratch, bounded, so a frame is a pure function of now_ms + state.
 *
 * Typing speed (wpm) sets the tour speed; each key press (press counter
 * increased) advances one extra move immediately.
 *
 * Left:  8x8 board with grid and checker texture, the trail of recent moves
 *        (bright squares for the last moves, dots for older ones), the 5 px
 *        knight sprite on the current square, TOUR n/64 footer.
 * Right: big 3x move number 1-64, from-to coordinates (e.g. E4>D6), the
 *        WARNSDORFF label, a 64-step progress bar, WPM readout and a blinking
 *        cursor.
 *
 * Motion: easing family is symmetric (ease_in_out) for the knight glide,
 * decelerate (ease_out) for the landing-square fade-in, accelerate
 * (ease_in) for the aging trail decay.
 * HERO  = the knight sprite: the sim pre-computes each move's target so the
 *         sprite can glide toward it over the move interval along a sine
 *         arc (perpendicular offset, peaking mid-move) with ease-in-out
 *         spacing, crouching 1 px against the travel direction for the
 *         first 100 ms of each interval (anticipation / landing
 *         compression).
 * SUPPORT = the trail: the landing square fades in through a Bayer density
 *         ramp over 200 ms after the knight lands (follow-through), recent
 *         squares stay bright, older dots dim with an ease-in decay as they
 *         age; the right-half from-to line keeps showing the previous move
 *         for 100 ms after a landing (follow-through).
 * TEXTURE = checker board, blinking cursor (200 ms) and KEY=+MOVE hint
 *           (400 ms) — status blinkers stay binary by design.
 * All beats are multiples of 100 ms (sim tick 100 ms, move interval
 * 500 ms at rest down to 100 ms at full typing speed); the glide arc is
 * the one wow moment.
 */
#include "oled_canvas.h"

#define TICK_MS 100u                 /* sim tick, quantized to 100 ms frames */
#define PERIOD 4096u                  /* ticks per epoch; bounds re-simulation */
#define BOARD_Y 16
#define TMS_MIN 100                  /* ms per move at max wpm */
#define TMS_MAX 500                  /* ms per move at wpm 0 */
#define MAX_EXTRA 8u                 /* extra moves per render call */

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: landings */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: aging exits */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: glides */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

static const int KDX[8] = {1, 2, 2, 1, -1, -2, -2, -1};
static const int KDY[8] = {-2, -1, 1, 2, 2, 1, -1, -2};

/* 5x5 knight sprite, row-major MSB-first. */
static const uint8_t KNIGHT[5] = {0x04, 0x0E, 0x1F, 0x0E, 0x0A};

typedef struct {
    uint32_t last_ms;                /* last seen now_ms (strictly-greater guard) */
    uint32_t last_presses;
    int started;
    uint32_t tick;                   /* raw tick = now_ms / TICK_MS at last advance */
    uint32_t step;                   /* tick inside the current epoch */
    uint32_t game;                   /* epoch index */
    uint32_t rtick;                  /* raw tick of the current sim step */
    uint32_t acc;                    /* ms accumulated toward the next move */
    uint8_t visited[64];
    uint8_t path[64];                /* cell indices in visit order */
    int move;                        /* cells visited in the current tour, 1..64 */
    int cx, cy;                      /* current cell */
    int next;                        /* pre-computed target cell, -1 if none */
    uint32_t seed;
} kn_t;

static kn_t G;

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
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

static int in_board(int x, int y) {
    return x >= 0 && x < 8 && y >= 0 && y < 8;
}

/* Warnsdorff tie-break helper: how many onward moves from (cx,cy)? */
static int onward_count(int cx, int cy) {
    int n = 0;
    for (int k = 0; k < 8; k++) {
        int nx = cx + KDX[k], ny = cy + KDY[k];
        if (in_board(nx, ny) && !G.visited[ny * 8 + nx]) n++;
    }
    return n;
}

/* Pick the legal unvisited target with the fewest onward moves. */
static int choose_move(void) {
    int best = -1, best_cnt = 99, best_cell = 99;
    for (int k = 0; k < 8; k++) {
        int nx = G.cx + KDX[k], ny = G.cy + KDY[k];
        if (!in_board(nx, ny)) continue;
        int cell = ny * 8 + nx;
        if (G.visited[cell]) continue;
        int c = onward_count(nx, ny);
        if (c < best_cnt || (c == best_cnt && cell < best_cell)) {
            best = cell;
            best_cnt = c;
            best_cell = cell;
        }
    }
    return best;
}

static void tour_start(uint32_t seed) {
    G.seed = seed;
    uint32_t h = hash32(seed * 0x9e3779b9u + 17u);
    int start = (int)(h % 64u);
    for (int i = 0; i < 64; i++) G.visited[i] = 0;
    G.visited[start] = 1;
    G.path[0] = (uint8_t)start;
    G.move = 1;
    G.cx = start % 8;
    G.cy = start / 8;
    G.acc = 0;
    G.next = choose_move();          /* pre-compute so the render can glide */
}

static void do_move(void) {
    /* Apply the pre-computed target (pick one if none is pending), then
       pre-compute the following target. Choosing early is equivalent to
       choosing late: the visited set cannot change in between, so the
       Warnsdorff tour is identical. */
    int next = G.next >= 0 ? G.next : choose_move();
    if (next < 0 || G.move >= 64) {     /* tour done or stuck: start a new one */
        tour_start(hash32(G.seed ^ 0xb5297u));
        return;
    }
    G.visited[next] = 1;
    G.path[G.move] = (uint8_t)next;
    G.move++;
    G.cx = next % 8;
    G.cy = next / 8;
    G.next = choose_move();
}

static void init_game(uint32_t seed) {
    G.step = 0;
    tour_start(seed);
}

static void step_sim(uint8_t wpm) {
    /* wpm = tour speed; interval quantized to 100 ms frames:
       500 ms per move at rest down to 100 ms at wpm >= 100 */
    int tms = TMS_MAX - (int)(wpm / 25u) * 100;
    if (tms < TMS_MIN) tms = TMS_MIN;
    G.acc += TICK_MS;
    while (G.acc >= (uint32_t)tms) {
        G.acc -= (uint32_t)tms;
        do_move();
    }
}

static void advance(const kso_state_t *s) {
    if (s->now_ms <= G.last_ms) return;      /* advance only on strictly greater now */
    uint32_t target = s->now_ms / TICK_MS;
    if (!G.started || target < G.tick || target - G.tick > PERIOD) {
        /* bounded re-simulation of the current epoch (fresh process) */
        uint32_t st = target % PERIOD;
        G.game = target / PERIOD;
        init_game(hash32(G.game ^ 0x77aa11u));
        uint32_t base = target - st;
        for (uint32_t i = 0; i < st; i++) {
            G.rtick = base + i;
            G.step = i + 1u;
            step_sim(s->wpm);
        }
        G.rtick = target;
    } else {
        uint32_t n = target - G.tick;
        for (uint32_t i = 0; i < n; i++) {
            G.step++;
            G.rtick++;
            if (G.step >= PERIOD) {
                G.game++;
                G.step = 0;
                G.rtick = G.game * PERIOD;
                init_game(hash32(G.game ^ 0x77aa11u));
            }
            step_sim(s->wpm);
        }
    }
    G.tick = target;
    G.last_ms = s->now_ms;
    if (!G.started) {
        G.started = 1;
        G.last_presses = s->left_presses + s->right_presses;
    } else {
        uint32_t tot = s->left_presses + s->right_presses;
        if (tot > G.last_presses) {
            uint32_t extra = tot - G.last_presses;
            if (extra > MAX_EXTRA) extra = MAX_EXTRA;
            for (uint32_t k = 0; k < extra; k++) do_move();  /* each press = +1 move */
            G.last_presses = tot;
        }
    }
}

static void cell_name(int cell, char *out) {
    out[0] = (char)('A' + cell % 8);
    out[1] = (char)('8' - cell / 8);
    out[2] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 1, "KNIGHT", true);

    /* board grid, 8x8 cells of 8 px from y=BOARD_Y */
    for (int i = 0; i <= 8; i++) {
        kso_vline(c, i * 8, BOARD_Y, 64, true);
        kso_hline(c, 0, BOARD_Y + i * 8, 64, true);
    }
    /* checker texture */
    for (int cy = 0; cy < 8; cy++) {
        for (int cx = 0; cx < 8; cx++) {
            if (((cx + cy) & 1) == 0)
                kso_fill_rect(c, cx * 8 + 3, BOARD_Y + cy * 8 + 3, 2, 2, true);
        }
    }
    /* trail of visited cells: the landing square fades in through a Bayer
       density ramp over 200 ms after the knight lands (follow-through);
       the previous five stay bright; older dots dim with an ease-in decay
       as they age (exit) */
    for (int i = 0; i < G.move; i++) {
        int cell = G.path[i];
        int px = cell % 8, py = cell / 8;
        int age = G.move - 1 - i;                 /* 0 = most recent */
        if (age == 0) {
            uint32_t land = G.acc < 200u ? G.acc : 200u;
            int density = (ease_out((int)(land * 256u / 200u)) * 16) / 256;
            for (int j = 0; j < 4; j++) {
                for (int k = 0; k < 4; k++) {
                    int qx = px * 8 + 2 + k, qy = BOARD_Y + py * 8 + 2 + j;
                    if (dither_px(qx, qy, density)) kso_px(c, qx, qy, true);
                }
            }
        } else if (age < 6) {
            kso_fill_rect(c, px * 8 + 2, BOARD_Y + py * 8 + 2, 4, 4, true);
        } else {
            int d = age - 6;
            if (d > 14) d = 14;
            int density = 16 - (ease_in(d * 256 / 14) * 16) / 256;
            if (dither_px(px * 8 + 4, BOARD_Y + py * 8 + 4, density))
                kso_px(c, px * 8 + 4, BOARD_Y + py * 8 + 4, true);
        }
    }
    /* Knight sprite (HERO): glides from the current cell toward the
       pre-computed next cell along a sine arc (perpendicular offset,
       peaking mid-move) with ease-in-out spacing over the move interval,
       crouching 1 px against the travel direction for the first 100 ms
       (anticipation / landing compression). */
    int tms = TMS_MAX - (int)(s->wpm / 25u) * 100;
    if (tms < TMS_MIN) tms = TMS_MIN;
    int kx = G.cx * 8 + 1, ky = BOARD_Y + G.cy * 8 + 1;
    if (G.next >= 0) {
        int dx = G.next % 8 - G.cx, dy = G.next / 8 - G.cy;
        int p = (int)(G.acc * 256u / (uint32_t)tms);
        if (p > 256) p = 256;
        int e = ease_in_out(p);
        kx += (dx * 8 * e) / 256;
        ky += (dy * 8 * e) / 256;
        int arc = (kso_sin32((uint32_t)(p / 16)) * 2) / 127;   /* -2..2 px */
        kx += (-dy * arc) / 2;                                 /* perpendicular */
        ky += (dx * arc) / 2;
        if (G.acc < 100u) {                   /* anticipation crouch */
            kx -= dx > 0 ? 1 : (dx < 0 ? -1 : 0);
            ky -= dy > 0 ? 1 : (dy < 0 ? -1 : 0);
        }
    }
    kso_blit_mask(c, kx, ky, 5, 5, KNIGHT, true);
    kso_px(c, kx + 3, ky + 1, false);     /* eye */

    kso_draw_text(c, 2, 86, "TOUR", true);
    draw_u32(c, 30, 86, (uint32_t)G.move);
    kso_draw_text(c, 46, 86, "/64", true);
    if (((s->now_ms / 400u) & 1u) == 0u) kso_draw_text(c, 2, 98, "KEY=+MOVE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "MOVE", true);

    /* big move number, 3x scale like the status PoC */
    char n[4];
    if (G.move < 10) {
        n[0] = (char)('0' + G.move);
        n[1] = '\0';
    } else {
        n[0] = (char)('0' + (G.move / 10) % 10);
        n[1] = (char)('0' + G.move % 10);
        n[2] = '\0';
    }
    int w = kso_text_width(n);
    for (const char *p = n; *p; p++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, 32 - w / 2 + (int)(p - n) * 18 + col * 3,
                                  12 + row * 3, 3, 3, true);
                }
            }
        }
    }
    if (((s->now_ms / 200u) & 1u) == 0u) kso_px(c, 60, 12, true);  /* blink cursor */

    /* from-to coordinates; for the first 100 ms after a landing the line
       still shows the previous move, then updates (follow-through) */
    char a[3], b[3], line[8];
    int i_from = G.move - 2, i_to = G.move - 1;
    if (G.acc < 100u && G.move >= 3) {
        i_from = G.move - 3;
        i_to = G.move - 2;
    }
    if (i_from < 0) i_from = 0;
    if (i_to < 0) i_to = 0;
    int from = G.path[i_from];
    int to = G.path[i_to];
    cell_name(from, a);
    cell_name(to, b);
    line[0] = a[0]; line[1] = a[1]; line[2] = '-'; line[3] = '>';
    line[4] = b[0]; line[5] = b[1]; line[6] = '\0';
    kso_draw_text_centered(c, 32, 42, line, true);

    kso_draw_text_centered(c, 32, 56, "WARNSDORFF", true);

    /* progress bar over the 64 tour steps, dithered leading edge */
    kso_rect(c, 2, 70, 60, 6, true);
    int fw = (G.move * 58) / 64;
    if (fw > 0) {
        kso_fill_rect(c, 3, 71, fw, 4, true);
        for (int j = 0; j < 4; j++) {
            if (dither_px(3 + fw, 71 + j, 8)) kso_px(c, 3 + fw, 71 + j, true);
        }
    }

    kso_draw_text(c, 2, 84, "WPM", true);
    draw_u32(c, 26, 84, s->wpm);
    kso_draw_text(c, 2, 96, "SPD", true);
    draw_u32(c, 26, 96, (uint32_t)(1u + s->wpm / 40u));
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
