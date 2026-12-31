// Animation: always
/*
 * PoC 909 — "Sierpinski" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: both halves are pure integer functions of now_ms, re-derived
 * from scratch every frame (no state carried between frames). The same
 * Sierpinski gasket is shown two ways. Left is the chaos game: a tiny LCG
 * (state = state*1103515245 + 12345, fixed seed) re-run from step 0 up to
 * step = (now_ms/6) % 4000, each step jumping halfway toward a pseudo-random
 * triangle vertex and plotting one dot. Right is Pascal's triangle mod 2
 * (Lucas' theorem yields the same gasket): cell (row n, col k) is lit iff
 * (k & ~n) == 0, i.e. the set bits of k are a subset of the bits of n.
 *
 * Left:  framed triangle filling with chaos-game dots, a box cursor on the
 *        newest point, PTS counter and step window below.
 * Right: 32 centred rows of Pascal mod 2 scrolling upward with now_ms,
 *        a "ROW nn" readout and a scroll progress bar.
 */
#include "oled_canvas.h"

#define CHAOS_SEED   0x5EEDu   /* fixed LCG seed: identical replay each frame */
#define CHAOS_MS     6u        /* ms per chaos step */
#define CHAOS_MAX    4000u     /* step window before wrap */
#define PASCAL_TOP   12        /* first field row */
#define PASCAL_ROWS  32        /* rows on screen */
#define PASCAL_PITCH 3         /* px per row: 2 lit + 1 gap */

/* Triangle the chaos game lives in: apex up, base just above the labels. */
static const int TRI_X[3] = {32, 6, 58};
static const int TRI_Y[3] = {14, 98, 98};

/* Zero-padded decimal, `digits` wide, wraps at 10^digits. */
static void decn(char *out, uint32_t v, int digits) {
    uint32_t mod = 1u;
    for (int i = 0; i < digits; i++) mod *= 10u;
    v %= mod;
    for (int i = digits - 1; i >= 0; i--) {
        out[i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    out[digits] = '\0';
}

/* Left half: chaos game replayed from the seed up to the current step. */
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = (s->now_ms / CHAOS_MS) % CHAOS_MAX;

    kso_draw_text_centered(c, 32, 2, "CHAOS GAME", true);

    /* triangle outline with a dot on each vertex */
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3;
        kso_line(c, TRI_X[i], TRI_Y[i], TRI_X[j], TRI_Y[j], true);
        kso_fill_circle(c, TRI_X[i], TRI_Y[i], 1, true);
    }

    /* LCG chaos game: steps [0, step) replayed from the fixed seed */
    uint32_t rng = CHAOS_SEED;
    int x = TRI_X[0], y = TRI_Y[0];
    for (uint32_t i = 0u; i < step; i++) {
        rng = rng * 1103515245u + 12345u;
        int v = (int)((rng >> 16) % 3u);   /* high bits: the low bits are weak */
        x = (x + TRI_X[v]) / 2;             /* jump halfway toward vertex v */
        y = (y + TRI_Y[v]) / 2;
        kso_px(c, x, y, true);
    }
    kso_rect(c, x - 2, y - 2, 5, 5, true); /* cursor box on the newest point */

    kso_hline(c, 2, 104, 60, true);
    char b[5];
    decn(b, step, 4);
    kso_draw_text(c, 4, 110, "PTS", true);
    kso_draw_text(c, 28, 110, b, true);
    kso_draw_text(c, 4, 118, "MAX", true);
    kso_draw_text(c, 28, 118, "4000", true);
}

/* Right half: Pascal's triangle mod 2, rows scrolled by now_ms. */
static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t row0 = (s->now_ms / 40u) % 64u; /* top visible row */

    kso_draw_text_centered(c, 32, 2, "PASCAL%2", true);

    for (int j = 0; j < PASCAL_ROWS; j++) {
        int n = (int)((row0 + (uint32_t)j) % 64u);
        int y = PASCAL_TOP + j * PASCAL_PITCH;
        int x0 = 32 - (n + 1) / 2;         /* centred row, at most 64 px wide */
        for (int k = 0; k <= n; k++) {
            if ((k & ~n) == 0) {           /* k's bits are a subset of n's */
                kso_vline(c, x0 + k, y, 2, true);
            }
        }
    }

    kso_hline(c, 2, 110, 60, true);
    char r[3];
    decn(r, (row0 + (uint32_t)(PASCAL_ROWS - 1)) % 64u, 2); /* newest row */
    kso_draw_text(c, 15, 116, "ROW", true);
    kso_draw_text(c, 33, 116, r, true);

    int w = (int)((row0 * 46u) / 64u);      /* scroll progress in the window */
    kso_rect(c, 9, 122, 46, 5, true);
    if (w > 0) kso_fill_rect(c, 10, 123, w, 3, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
