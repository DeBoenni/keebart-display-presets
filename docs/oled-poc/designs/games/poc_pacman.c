// Animation: always
/*
 * PoC 217 — "Pac-Maze" (OLED 64x128, Sofle Choc Pro).
 *
 * A Pac-Man demake on a 15x13 maze of 4 px tiles. The game lives in one
 * static sim struct. Writable state only ever advances inside the
 * strictly-greater-now_ms guard in advance(); when a call jumps further
 * than PERIOD ticks (fresh boot, preview harness) the epoch is re-simulated
 * from scratch, bounded, so a frame is a pure function of now_ms + state and
 * the harness can diff frames across processes.
 *
 * Typing speed (wpm) sets the ghost speed; a key press (press counter
 * increased) drops a power pellet and sends the ghosts fleeing for 3 s.
 *
 * Left:  maze walls as filled 4 px tiles, pellets and power pellets, a
 *        4-frame mouth pac sprite, two chasing ghosts, and a footer with
 *        the remaining dot count, a fright bar and the power-pellet pips.
 * Right: SCORE, HI, life dots, CHASE/SCATTER label (blinking just before a
 *        switch), fright countdown, WPM readout and a mini pac patrolling
 *        the bottom strip.
 *
 * Motion: hero = pac + ghosts on the maze sim; the bottom-strip mini pac
 *   now patrols on an ease_in_out ping-pong (no teleport wrap) and the
 *   frightened ghosts flash via Bayer dither in the last second of fright
 *   (100 ms toggle). Mouth and skirt frames quantized to 100 ms. The 30 ms
 *   sim tick is sub-frame physics granularity, invisible at 10 fps; every
 *   render-visible duration is a multiple of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]; symmetric ease (patrol ping-pong). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int c = kso_sin32((uint32_t)((t * 16) / 256 + 8));   /* cos: 127 -> -127 */
    return 128 - (c * 128) / 127;
}

/* Ordered-dither pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[(y & 3) * 4 + (x & 3)] < level) kso_px(c, x, y, true);
}

#define MCOLS 15
#define MROWS 13
#define TICK_MS 30u
#define PERIOD 2048u                 /* ticks per epoch; bounds re-simulation */
#define CHASE_TICKS 233u             /* 7 s chase, then 3 s scatter */
#define SCATTER_TICKS 100u
#define FRIGHT_TICKS 100u            /* 3 s of fleeing ghosts */
#define FIELD_X 2
#define FIELD_Y 12

static const char MAZE[MROWS][MCOLS + 1] = {
    "###############",
    "#......#......#",
    "#o##.#.#.#.##o#",
    "#.##.#.#.#.##.#",
    "#.............#",
    "#.##.##.##.##.#",
    "#......#......#",
    "#.##.#.#.#.##.#",
    "#o...#...#...o#",
    "#.##.#.#.#.##.#",
    "#......#......#",
    "#.##.#.#.#.##.#",
    "###############"
};

static const int DX[4] = {0, 1, 0, -1};   /* up, right, down, left */
static const int DY[4] = {-1, 0, 1, 0};
static const int PW_X[4] = {1, 13, 1, 13};
static const int PW_Y[4] = {2, 2, 8, 8};

typedef struct {
    uint32_t last_ms;                /* last seen now_ms (strictly-greater guard) */
    uint32_t last_presses;
    int started;
    uint32_t tick;                   /* raw tick = now_ms / TICK_MS at last advance */
    uint32_t step;                   /* tick inside the current epoch */
    uint32_t game;                   /* epoch index */
    uint32_t rtick;                  /* raw tick of the current sim step */
    int px, py;                      /* pac centre, quarter-px rel. to field origin */
    int pdir;                        /* -1 = stopped */
    int gx[2], gy[2], gdir[2];       /* ghost centres + heading */
    uint8_t pellet[MROWS * MCOLS];   /* 0 gone, 1 dot, 2 power pellet */
    uint32_t fright_until;           /* rtick until which ghosts flee */
    uint32_t score, hi;
    int lives;
    uint32_t seed;
} pac_t;

static pac_t G;

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static int wall_at(int cx, int cy) {
    if (cx < 0 || cx >= MCOLS || cy < 0 || cy >= MROWS) return 1;
    return MAZE[cy][cx] == '#';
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

static void reset_pellets(void) {
    for (int cy = 0; cy < MROWS; cy++) {
        for (int cx = 0; cx < MCOLS; cx++) {
            char ch = MAZE[cy][cx];
            G.pellet[cy * MCOLS + cx] =
                (ch == 'o') ? 2u : (ch == '.') ? 1u : 0u;
        }
    }
}

static void init_game(uint32_t seed) {
    G.seed = seed;
    G.step = 0;
    G.px = 7 * 16 + 8;  G.py = 4 * 16 + 8;  G.pdir = 1;
    G.gx[0] = 5 * 16 + 8;  G.gy[0] = 4 * 16 + 8;  G.gdir[0] = 3;
    G.gx[1] = 9 * 16 + 8;  G.gy[1] = 4 * 16 + 8;  G.gdir[1] = 1;
    reset_pellets();
    G.fright_until = 0u;
    G.score = 0u;
    G.lives = 3;
}

/* Manhattan distance from (cx,cy) to the nearest remaining pellet. */
static int nearest_pellet(int cx, int cy) {
    int best = 999;
    for (int i = 0; i < MROWS * MCOLS; i++) {
        if (G.pellet[i] == 0u) continue;
        int px = i % MCOLS, py = i / MCOLS;
        int d = (px > cx ? px - cx : cx - px) +
                (py > cy ? py - cy : cy - py);
        if (d < best) best = d;
    }
    return best;
}

static int is_frightened(void) {
    return G.rtick < G.fright_until;
}

/* Self-playing pac: head for the nearest pellet, shun live ghosts. */
static int pac_decide(int cx, int cy) {
    int frightened = is_frightened();
    int rev = (G.pdir >= 0) ? ((G.pdir + 2) & 3) : -1;
    int best = -1, best_cost = 0;
    for (int d = 0; d < 4; d++) {
        if (d == rev) continue;
        int nx = cx + DX[d], ny = cy + DY[d];
        if (wall_at(nx, ny)) continue;
        int cost = nearest_pellet(nx, ny);
        if (d == G.pdir) cost -= 2;          /* prefer going straight */
        for (int g = 0; g < 2; g++) {
            if (G.gx[g] / 16 == nx && G.gy[g] / 16 == ny)
                cost += frightened ? -100 : 60;
        }
        if (best < 0 || cost < best_cost) { best = d; best_cost = cost; }
    }
    if (best < 0 && rev >= 0 && !wall_at(cx + DX[rev], cy + DY[rev]))
        best = rev;                         /* dead end: turn around */
    return best;
}

/* Chase the pac, retreat to a corner in scatter, flee when frightened. */
static int ghost_decide(int g, int cx, int cy) {
    int frightened = is_frightened();
    int tx, ty;
    if (frightened) {
        tx = G.px / 16;  ty = G.py / 16;
    } else if ((G.rtick % (CHASE_TICKS + SCATTER_TICKS)) >= CHASE_TICKS) {
        tx = (g == 0) ? 1 : MCOLS - 2;  ty = 1;      /* scatter corners */
    } else {
        tx = G.px / 16;  ty = G.py / 16;             /* chase the pac */
    }
    int rev = (G.gdir[g] + 2) & 3;
    int best = -1, best_d = 0;
    for (int d = 0; d < 4; d++) {
        if (d == rev) continue;
        int nx = cx + DX[d], ny = cy + DY[d];
        if (wall_at(nx, ny)) continue;
        int dist = (nx > tx ? nx - tx : tx - nx) +
                   (ny > ty ? ny - ty : ty - ny);
        if (frightened) dist = -dist;       /* fleeing: maximise distance */
        if (best < 0 || dist < best_d) { best = d; best_d = dist; }
    }
    if (best < 0 && !wall_at(cx + DX[rev], cy + DY[rev])) best = rev;
    return best;
}

/*
 * Tile-based movement in quarter-pixel coordinates: tile (cx,cy) spans
 * [cx*16, cx*16+16), its centre is offset 8. Turns and wall stops are only
 * decided at a tile centre.
 */
static void step_actor(int *x, int *y, int *dir, int want, int spd) {
    int cx = *x / 16, cy = *y / 16;
    int ox = *x - cx * 16, oy = *y - cy * 16;
    int horiz = (*dir == 1 || *dir == 3 || *dir < 0);
    int at_center = (*dir < 0) ? 1 : (horiz ? (ox == 8) : (oy == 8));
    if (at_center) {
        if (want >= 0 && !wall_at(cx + DX[want], cy + DY[want])) *dir = want;
        if (*dir >= 0 && wall_at(cx + DX[*dir], cy + DY[*dir])) {
            if (horiz) *x = cx * 16 + 8;
            else       *y = cy * 16 + 8;
            *dir = -1;
        }
    }
    if (*dir >= 0) {
        *x += DX[*dir] * spd;
        *y += DY[*dir] * spd;
    }
}

static void reset_positions(void) {
    G.px = 7 * 16 + 8;  G.py = 4 * 16 + 8;  G.pdir = 1;
    G.gx[0] = 5 * 16 + 8;  G.gy[0] = 4 * 16 + 8;  G.gdir[0] = 3;
    G.gx[1] = 9 * 16 + 8;  G.gy[1] = 4 * 16 + 8;  G.gdir[1] = 1;
    G.fright_until = 0u;
}

static void step_sim(uint8_t wpm) {
    int frightened = is_frightened();
    int gspd = 1 + (int)wpm / 60;           /* wpm = ghost speed, pac stays faster */
    if (gspd > 6) gspd = 6;
    if (frightened && gspd > 2) gspd = 2;

    int want = pac_decide(G.px / 16, G.py / 16);
    step_actor(&G.px, &G.py, &G.pdir, want, 4);
    for (int g = 0; g < 2; g++) {
        int gw = ghost_decide(g, G.gx[g] / 16, G.gy[g] / 16);
        step_actor(&G.gx[g], &G.gy[g], &G.gdir[g], gw, gspd);
    }

    /* eat the pellet under the pac when it sits on a tile centre */
    if ((G.px % 16) == 8 && (G.py % 16) == 8) {
        int idx = (G.py / 16) * MCOLS + (G.px / 16);
        if (G.pellet[idx] == 1u) {
            G.pellet[idx] = 0u;
            G.score += 10u;
        } else if (G.pellet[idx] == 2u) {
            G.pellet[idx] = 0u;
            G.score += 50u;
            G.fright_until = G.rtick + FRIGHT_TICKS;   /* ghosts flee 3 s */
        }
    }

    /* ghost contact */
    int ptx = G.px / 16, pty = G.py / 16;
    for (int g = 0; g < 2; g++) {
        if (G.gx[g] / 16 != ptx || G.gy[g] / 16 != pty) continue;
        if (frightened) {
            G.score += 200u;
            G.gx[g] = (g == 0 ? 5 : 9) * 16 + 8;
            G.gy[g] = 4 * 16 + 8;
            G.gdir[g] = (g == 0) ? 3 : 1;
        } else {
            G.lives--;
            if (G.lives <= 0) {
                G.score = 0u;
                G.lives = 3;
                reset_pellets();
            }
            reset_positions();
        }
    }
    if (G.score > G.hi) G.hi = G.score;
}

static void advance(const kso_state_t *s) {
    if (s->now_ms <= G.last_ms) return;      /* advance only on strictly greater now */
    uint32_t target = s->now_ms / TICK_MS;
    if (!G.started || target < G.tick || target - G.tick > PERIOD) {
        /* bounded re-simulation of the current epoch (fresh process) */
        uint32_t st = target % PERIOD;
        G.game = target / PERIOD;
        init_game(hash32(G.game ^ 0x5ac17u));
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
                init_game(hash32(G.game ^ 0x5ac17u));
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
            /* press drops a power pellet at the pac; ghosts flee 3 s */
            int idx = (G.py / 16) * MCOLS + (G.px / 16);
            if (G.pellet[idx] == 0u) G.pellet[idx] = 2u;
            G.fright_until = G.rtick + FRIGHT_TICKS;
            G.last_presses = tot;
        }
    }
}

/* 4x4 pac with a 4-frame mouth opening toward dir. */
static void draw_pac_sprite(kso_canvas_t *c, int x, int y, int dir, int frame) {
    kso_fill_rect(c, x, y, 4, 4, true);
    if (frame == 0 || dir < 0) return;
    int dx = DX[dir], dy = DY[dir];
    if (dx != 0) {
        int ex = x + (dx > 0 ? 3 : 0);
        if (frame == 2) kso_vline(c, ex, y, 4, false);
        else { kso_px(c, ex, y + 1, false); kso_px(c, ex, y + 2, false); }
    } else {
        int ey = y + (dy > 0 ? 3 : 0);
        if (frame == 2) kso_hline(c, x, ey, 4, false);
        else { kso_px(c, x + 1, ey, false); kso_px(c, x + 2, ey, false); }
    }
}

/* 4x4 ghost: solid with eyes and a wavy skirt, or a scared outline. */
static void draw_ghost_sprite(kso_canvas_t *c, int x, int y, int scared,
                              uint32_t now) {
    if (scared) {
        kso_rect(c, x, y, 4, 4, true);
        kso_px(c, x + 1, y + 1, true);
        kso_px(c, x + 2, y + 2, true);
        return;
    }
    kso_fill_rect(c, x, y, 4, 4, true);
    kso_px(c, x + 1, y + 1, false);
    kso_px(c, x + 2, y + 1, false);
    if (((now / 100u) & 1u) == 0u) {
        kso_px(c, x, y + 3, false);
        kso_px(c, x + 2, y + 3, false);
    } else {
        kso_px(c, x + 1, y + 3, false);
        kso_px(c, x + 3, y + 3, false);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 1, "PAC-MAZE", true);

    for (int cy = 0; cy < MROWS; cy++) {
        for (int cx = 0; cx < MCOLS; cx++) {
            int x = FIELD_X + cx * 4, y = FIELD_Y + cy * 4;
            char ch = MAZE[cy][cx];
            if (ch == '#') { kso_fill_rect(c, x, y, 4, 4, true); continue; }
            uint8_t p = G.pellet[cy * MCOLS + cx];
            if (p == 1u) {
                kso_px(c, x + 1, y + 1, true);
            } else if (p == 2u) {
                kso_px(c, x, y + 1, true);   kso_px(c, x + 3, y + 1, true);
                kso_px(c, x + 1, y, true);   kso_px(c, x + 1, y + 3, true);
                kso_px(c, x + 1, y + 1, true); kso_px(c, x + 2, y + 1, true);
                kso_px(c, x + 2, y + 2, true);
            }
        }
    }

    int frightened = is_frightened();
    int frame = (int)((s->now_ms / 100u) & 3u);
    draw_pac_sprite(c, FIELD_X + G.px / 4 - 2, FIELD_Y + G.py / 4 - 2,
                    G.pdir, frame);
    for (int g = 0; g < 2; g++) {
        int sx2 = FIELD_X + G.gx[g] / 4 - 2;
        int sy2 = FIELD_Y + G.gy[g] / 4 - 2;
        draw_ghost_sprite(c, sx2, sy2, frightened, s->now_ms);
        /* classic end-of-fright flash: Bayer dither, 100 ms toggle, last second */
        if (frightened && G.fright_until > G.rtick && G.fright_until - G.rtick < 33u) {
            int lvl = ((s->now_ms / 100u) & 1u) ? 16 : 6;
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++)
                    dither_px(c, sx2 + i, sy2 + j, lvl);
        }
    }

    kso_hline(c, 0, 66, 64, true);
    int dots = 0;
    for (int i = 0; i < MROWS * MCOLS; i++) if (G.pellet[i] != 0u) dots++;
    kso_draw_text(c, 2, 70, "DOTS", true);
    draw_u32(c, 32, 70, (uint32_t)dots);

    if (frightened) {
        uint32_t rem = (G.fright_until > G.rtick) ? (G.fright_until - G.rtick) : 0u;
        int w = (int)(rem * 30u / FRIGHT_TICKS);
        if (w > 30) w = 30;
        kso_draw_text(c, 2, 82, "FEAR", true);
        kso_rect(c, 30, 82, 32, 7, true);
        if (w > 0) kso_fill_rect(c, 31, 83, w, 5, true);
    } else {
        kso_draw_text(c, 2, 82, "CALM", true);
    }

    for (int i = 0; i < 4; i++) {
        int idx = PW_Y[i] * MCOLS + PW_X[i];
        int x = 10 + i * 14;
        if (G.pellet[idx] == 2u) kso_fill_circle(c, x, 100, 2, true);
        else kso_px(c, x, 100, true);
    }
    kso_draw_text(c, 2, 96, "PWR", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int scatter = ((G.rtick % (CHASE_TICKS + SCATTER_TICKS)) >= CHASE_TICKS);
    uint32_t ph = G.rtick % (CHASE_TICKS + SCATTER_TICKS);
    uint32_t ticks_left = (ph < CHASE_TICKS) ? (CHASE_TICKS - ph)
                                             : (CHASE_TICKS + SCATTER_TICKS - ph);

    kso_draw_text(c, 2, 2, "SCORE", true);
    draw_u32(c, 2, 12, G.score);
    kso_draw_text(c, 2, 26, "HI", true);
    draw_u32(c, 2, 36, G.hi);

    kso_draw_text(c, 2, 50, "LIVES", true);
    int lv = G.lives > 3 ? 3 : G.lives;
    for (int i = 0; i < lv; i++) kso_fill_circle(c, 14 + i * 14, 62, 3, true);
    for (int i = lv; i < 3; i++) kso_px(c, 14 + i * 14, 62, true);

    /* mode label, blinking during the last second before a switch */
    int blink_off = (ticks_left < 33u) ? (int)((s->now_ms / 200u) & 1u) : 0;
    if (!blink_off)
        kso_draw_text_centered(c, 32, 76, scatter ? "SCATTER" : "CHASE", true);

    if (is_frightened()) {
        char b[10];
        uint32_t sec = (G.fright_until - G.rtick) * TICK_MS / 1000u + 1u;
        if (sec > 9u) sec = 9u;
        b[0] = 'F'; b[1] = 'R'; b[2] = 'I'; b[3] = 'G'; b[4] = 'H';
        b[5] = 'T'; b[6] = ' '; b[7] = (char)('0' + sec); b[8] = '\0';
        kso_draw_text(c, 2, 90, b, true);
    } else {
        kso_draw_text(c, 2, 90, "CALM", true);
    }

    /* bottom strip: mini pac patrols on an eased ping-pong (no teleport wrap) */
    kso_hline(c, 0, 106, 64, true);
    uint32_t pp = s->now_ms % 2000u;
    int pe = (pp < 1000u) ? ease_in_out((int)(pp * 256u / 1000u))
                          : ease_in_out((int)((2000u - pp) * 256u / 1000u));
    int mx = 2 + 56 * pe / 256;
    int frame = (int)((s->now_ms / 100u) & 3u);
    draw_pac_sprite(c, mx, 110, (pp < 1000u) ? 1 : 3, frame);

    kso_draw_text(c, 2, 120, "WPM", true);
    draw_u32(c, 26, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    advance(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
