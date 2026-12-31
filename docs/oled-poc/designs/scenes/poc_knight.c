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
 */
#include "oled_canvas.h"

#define TICK_MS 25u
#define PERIOD 4096u                  /* ticks per epoch; bounds re-simulation */
#define BOARD_Y 16
#define TMS_MIN 120                  /* ms per move at max wpm */
#define TMS_MAX 500                  /* ms per move at wpm 0 */
#define MAX_EXTRA 8u                 /* extra moves per render call */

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
}

static void do_move(void) {
    int next = choose_move();
    if (next < 0 || G.move >= 64) {     /* tour done or stuck: start a new one */
        tour_start(hash32(G.seed ^ 0xb5297u));
        return;
    }
    G.visited[next] = 1;
    G.path[G.move] = (uint8_t)next;
    G.move++;
    G.cx = next % 8;
    G.cy = next / 8;
}

static void init_game(uint32_t seed) {
    G.step = 0;
    tour_start(seed);
}

static void step_sim(uint8_t wpm) {
    /* wpm = tour speed */
    int tms = TMS_MAX - (int)wpm * 4;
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
    /* trail of visited cells: recent moves bright, older ones dots */
    for (int i = 0; i < G.move; i++) {
        int cell = G.path[i];
        int px = cell % 8, py = cell / 8;
        if (i >= G.move - 6)
            kso_fill_rect(c, px * 8 + 2, BOARD_Y + py * 8 + 2, 4, 4, true);
        else
            kso_px(c, px * 8 + 4, BOARD_Y + py * 8 + 4, true);
    }
    /* knight sprite on the current cell */
    int kx = G.cx * 8 + 1, ky = BOARD_Y + G.cy * 8 + 1;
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

    /* from-to coordinates */
    char a[3], b[3], line[8];
    int from = (G.move >= 2) ? G.path[G.move - 2] : G.path[0];
    int to = G.path[G.move - 1];
    cell_name(from, a);
    cell_name(to, b);
    line[0] = a[0]; line[1] = a[1]; line[2] = '-'; line[3] = '>';
    line[4] = b[0]; line[5] = b[1]; line[6] = '\0';
    kso_draw_text_centered(c, 32, 42, line, true);

    kso_draw_text_centered(c, 32, 56, "WARNSDORFF", true);

    /* progress bar over the 64 tour steps */
    kso_rect(c, 2, 70, 60, 6, true);
    int fw = (G.move * 58) / 64;
    if (fw > 0) kso_fill_rect(c, 3, 71, fw, 4, true);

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
