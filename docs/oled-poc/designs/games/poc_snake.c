// Animation: always
/*
 * PoC 6 — "Snake AI" (OLED 64x128, Sofle Choc Pro).
 *
 * An autonomous snake demo: a greedy demo-AI (seek the food, avoid walls and
 * its own body, prefer moves that keep its tail reachable via flood fill)
 * plays on an 8x13 cell grid. Fully deterministic from now_ms: the state at
 * time t is obtained by re-simulating at most GAME_TICKS bounded steps from a
 * seed derived from the game index, so the preset keeps no persistent state
 * and previews are reproducible. If the AI traps itself it restarts with a
 * new seed (X-eyes on the head for one tick).
 *
 * Left:  snake at 170 ms/tick, AUTO tag, score in the header, length footer.
 * Right: faster snake at 100 ms/tick, FAST tag, WPM footer.
 *
 * Motion: the head now eases from its previous cell into the new one
 *   (ease_out) with a 2 px perpendicular sine arc, so the slither reads
 *   organic instead of grid-teleporting; the body keeps its grid steps.
 *   Hero = head, support = body, texture = food with a Bayer-dithered
 *   breathing pulse (replaces the binary blink). Left tick quantized to
 *   200 ms; right stays 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; decelerate into rest (head settles into cell). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define COLS 8
#define ROWS 13
#define CELL 8
#define FIELD_Y 12                 /* playfield top edge in px; 12+13*8 = 116 */
#define MAX_CELLS (COLS * ROWS)    /* 104 */
#define GAME_TICKS 320u            /* bounded re-simulation length per game */

static const int8_t DX[4] = {0, 1, 0, -1};   /* up, right, down, left */
static const int8_t DY[4] = {-1, 0, 1, 0};

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

typedef struct {
    uint8_t x[MAX_CELLS];           /* body cells, head first */
    uint8_t y[MAX_CELLS];
    int len;
    int dir;
    uint8_t fx, fy;                /* food cell */
    int eats;                      /* food eaten in this life (seeds next food) */
    int score;                     /* cumulative score across lives of this game */
    bool dead;
    uint32_t seed;
} sim_t;

static void build_occ(const sim_t *g, uint8_t *occ) {
    for (int i = 0; i < MAX_CELLS; i++) occ[i] = 0;
    for (int i = 0; i < g->len; i++) occ[g->y[i] * COLS + g->x[i]] = 1;
}

static void place_food(sim_t *g, const uint8_t *occ) {
    for (uint32_t k = 0; k < 16u; k++) {
        uint32_t h = hash32(g->seed ^ ((uint32_t)g->eats * 2654435761u) ^ (k * 7919u + 13u));
        uint8_t cx = (uint8_t)(h % (uint32_t)COLS);
        uint8_t cy = (uint8_t)((h >> 8) % (uint32_t)ROWS);
        if (occ[cy * COLS + cx] == 0) {
            g->fx = cx;
            g->fy = cy;
            return;
        }
    }
    g->fx = g->x[0];               /* board full: park food on the head (win) */
    g->fy = g->y[0];
}

static void sim_init(sim_t *g, uint32_t seed) {
    g->seed = seed;
    g->len = 3;
    g->dead = false;
    g->eats = 0;
    g->score = 0;
    uint32_t h = hash32(seed);
    int hx = 2 + (int)(h % 4u);    /* 2..5, fits 3 cells in every direction */
    int hy = 6;
    g->dir = (int)((h >> 3) & 3u);
    g->x[0] = (uint8_t)hx;
    g->y[0] = (uint8_t)hy;
    for (int i = 1; i < 3; i++) {
        g->x[i] = (uint8_t)(hx - DX[g->dir] * i);
        g->y[i] = (uint8_t)(hy - DY[g->dir] * i);
    }
    g->fx = 0;
    g->fy = 0;
}

/*
 * Pick a direction: among moves that don't hit a wall or the body, prefer
 * moves whose flood-fill region still reaches the tail (survival), then the
 * one closest to the food. Returns -1 if trapped.
 */
static int choose_dir(const sim_t *g, const uint8_t *occ) {
    uint8_t w[MAX_CELLS];          /* work grid: 0 free, 1 wall, 2 visited */
    uint8_t q[MAX_CELLS];          /* BFS queue */
    int tail_idx = g->y[g->len - 1] * COLS + g->x[g->len - 1];
    int rev = (g->dir + 2) & 3;
    int best = -1;
    int best_rank = 0;              /* 2 = tail reachable, 1 = merely safe */
    int best_cost = 0;
    for (int d = 0; d < 4; d++) {
        if (d == rev && g->len > 1) continue;
        int nx = g->x[0] + DX[d];
        int ny = g->y[0] + DY[d];
        if (nx < 0 || nx >= COLS || ny < 0 || ny >= ROWS) continue;
        int idx = ny * COLS + nx;
        bool eating = (nx == g->fx && ny == g->fy);
        if (occ[idx] != 0 && !(idx == tail_idx && !eating)) continue;
        /* flood fill from the candidate head; the tail cell is free unless
           we are growing (then it stays and is a real wall) */
        memcpy(w, occ, (size_t)MAX_CELLS);
        bool clear_tail = !eating;
        if (clear_tail) w[tail_idx] = 0;
        int head = 0, tail = 0;
        q[tail++] = (uint8_t)idx;
        w[idx] = 2;
        int free_cnt = 0;
        bool tail_ok = false;
        while (head < tail) {
            int c = q[head++];
            free_cnt++;
            if (clear_tail && c == tail_idx) tail_ok = true;
            int cx = c % COLS, cy = c / COLS;
            for (int e = 0; e < 4; e++) {
                int ex = cx + DX[e], ey = cy + DY[e];
                if (ex < 0 || ex >= COLS || ey < 0 || ey >= ROWS) continue;
                int ei = ey * COLS + ex;
                if (w[ei] == 0) {
                    w[ei] = 2;
                    q[tail++] = (uint8_t)ei;
                }
            }
        }
        int manh = (nx > g->fx ? nx - g->fx : g->fx - nx) +
                   (ny > g->fy ? ny - g->fy : g->fy - ny);
        int rank = tail_ok ? 2 : 1;
        int cost = tail_ok ? manh * 64 - free_cnt : -free_cnt;
        if (d == g->dir) cost -= 8;    /* mild preference for going straight */
        if (rank > best_rank || (rank == best_rank && cost < best_cost)) {
            best_rank = rank;
            best_cost = cost;
            best = d;
        }
    }
    return best;
}

/* Re-simulate `step` ticks of the game window `seed` (bounded: step < GAME_TICKS). */
static void simulate(uint32_t step, uint32_t seed, sim_t *g) {
    uint8_t occ[MAX_CELLS];
    int score = 0;
    int life = 0;
    sim_init(g, hash32(seed ^ 0x5eedu));
    build_occ(g, occ);
    place_food(g, occ);
    for (uint32_t t = 0; t < step; t++) {
        if (g->dead) {
            life++;
            sim_init(g, hash32(seed ^ (uint32_t)life * 0x9e3779b9u));
            g->score = score;
            build_occ(g, occ);
            place_food(g, occ);
        }
        int d = choose_dir(g, occ);
        if (d < 0) {
            g->dead = true;
            continue;
        }
        int nx = g->x[0] + DX[d];
        int ny = g->y[0] + DY[d];
        bool eating = (nx == g->fx && ny == g->fy);
        int ox = g->x[g->len - 1];     /* old tail, to unmark occupancy */
        int oy = g->y[g->len - 1];
        for (int i = g->len - 1; i > 0; i--) {
            g->x[i] = g->x[i - 1];
            g->y[i] = g->y[i - 1];
        }
        g->x[0] = (uint8_t)nx;
        g->y[0] = (uint8_t)ny;
        g->dir = d;
        if (eating) {
            if (g->len < MAX_CELLS) g->len++;
            g->eats++;
            score++;
            build_occ(g, occ);
            place_food(g, occ);
        } else {
            occ[oy * COLS + ox] = 0;
            occ[ny * COLS + nx] = 1;
        }
    }
    g->score = score;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_half(kso_canvas_t *c, const kso_state_t *s,
                        uint32_t tick_ms, uint32_t salt, bool show_wpm) {
    uint32_t tick = s->now_ms / tick_ms;
    uint32_t step = tick % GAME_TICKS;
    uint32_t game = tick / GAME_TICKS;
    sim_t g;
    simulate(step, hash32(game ^ salt), &g);

    /* header: title + score */
    kso_draw_text(c, 2, 1, "SNAKE", true);
    kso_draw_text(c, 36, 1, "S", true);
    draw_u32(c, 42, 1, (uint32_t)g.score);

    /* playfield border: x 0..63, y 11..116 */
    kso_rect(c, 0, FIELD_Y - 1, (int)KSO_WIDTH, ROWS * CELL + 2, true);

    /* food: 4x4 block with a Bayer-dithered breathing pulse (texture) */
    if (!g.dead || (step & 1u) == 0u) {
        int lvl = 12 + kso_sin32(s->now_ms / 200u) * 4 / 127;   /* 8..16 */
        for (int j = 0; j < 4; j++)
            for (int i = 0; i < 4; i++)
                dither_px(c, g.fx * CELL + 2 + i, FIELD_Y + g.fy * CELL + 2 + j, lvl);
    }

    /* body, tail first so the head paints over it */
    for (int i = g.len - 1; i >= 1; i--) {
        kso_fill_rect(c, g.x[i] * CELL + 1, FIELD_Y + g.y[i] * CELL + 1, 6, 6, true);
    }

    /* head: eases from the previous cell into the new one (ease_out) with a
       2 px perpendicular arc, so the slither reads organic, not robotic */
    int fr = (int)((s->now_ms % tick_ms) * 256u / tick_ms);
    int e = ease_out(fr);
    int pcx = (g.len > 1 ? g.x[1] : g.x[0]) * CELL;
    int pcy = (g.len > 1 ? g.y[1] : g.y[0]) * CELL;
    int hcx = g.x[0] * CELL, hcy = g.y[0] * CELL;
    int hx = pcx + (hcx - pcx) * e / 256;
    int hy = FIELD_Y + pcy + (hcy - pcy) * e / 256;
    int ddx = hcx - pcx, ddy = hcy - pcy;
    int bump = kso_sin32((uint32_t)(fr / 16)) * 2 / 127;   /* 0..2..0 px */
    if (ddx != 0) hy += bump;
    else if (ddy != 0) hx += bump;
    kso_fill_rect(c, hx, hy, CELL, CELL, true);
    if (g.dead) {
        kso_px(c, hx + 2, hy + 2, false);
        kso_px(c, hx + 3, hy + 3, false);
        kso_px(c, hx + 4, hy + 4, false);
        kso_px(c, hx + 5, hy + 5, false);
        kso_px(c, hx + 5, hy + 2, false);
        kso_px(c, hx + 4, hy + 3, false);
        kso_px(c, hx + 3, hy + 4, false);
        kso_px(c, hx + 2, hy + 5, false);
    } else {
        int e1x = 2, e1y = 2, e2x = 5, e2y = 5;
        if (g.dir == 0)      { e1x = 2; e1y = 2; e2x = 5; e2y = 2; }  /* up */
        else if (g.dir == 1) { e1x = 5; e1y = 2; e2x = 5; e2y = 5; }  /* right */
        else if (g.dir == 2) { e1x = 2; e1y = 5; e2x = 5; e2y = 5; }  /* down */
        else                 { e1x = 2; e1y = 2; e2x = 2; e2y = 5; }  /* left */
        kso_px(c, hx + e1x, hy + e1y, false);
        kso_px(c, hx + e2x, hy + e2y, false);
    }

    /* footer */
    if (show_wpm) {
        kso_draw_text(c, 2, 119, "FAST", true);
        kso_draw_text(c, 26, 119, "WPM", true);
        draw_u32(c, 44, 119, s->wpm);
    } else {
        kso_draw_text(c, 2, 119, "AUTO", true);
        kso_draw_text(c, 28, 119, "LEN", true);
        draw_u32(c, 46, 119, (uint32_t)g.len);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_half(c, s, 200u, 0x51a11u, false);
    else            render_half(c, s, 100u, 0xd00du, true);
}
