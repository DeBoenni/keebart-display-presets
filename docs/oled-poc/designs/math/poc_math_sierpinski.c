// Animation: always
/*
 * PoC 909 — "Sierpinski" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: both halves are pure integer functions of now_ms, re-derived
 * from scratch every frame (no state carried between frames). The same
 * Sierpinski gasket is shown two ways. Left is the chaos game: a tiny LCG
 * (state = state*1103515245 + 12345, fixed seed) re-run from step 0 up to
 * the current step, each step jumping halfway toward a pseudo-random
 * triangle vertex and plotting one dot. Right is Pascal's triangle mod 2
 * (Lucas' theorem yields the same gasket): cell (row n, col k) is lit iff
 * (k & ~n) == 0, i.e. the set bits of k are a subset of the bits of n.
 *
 * Left:  framed triangle filling with chaos-game dots, a box cursor on the
 *        newest point, PTS counter and step window below.
 * Right: 32 centred rows of Pascal mod 2 scrolling upward with now_ms,
 *        a "ROW nn" readout and a scroll progress bar.
 *
 * Motion: the chaos-game reveal is eased — the step count advances with
 *   ease-in-out over a 24 s cycle (slow start, fast middle, gentle settle)
 *   instead of a linear 6 ms/step sawtooth, so the HERO gasket fills
 *   organically, and the field materializes through Bayer over the first
 *   200 ms of each cycle (follow-through). ANTICIPATION: during the last
 *   100 ms of the cycle the cursor box shrinks from 5x5 to 3x3 before the
 *   wrap. SUPPORT stagger: the PTS/MAX readouts re-reveal 100 ms apart at
 *   the cycle start and the PTS value lags 100 ms. The Pascal scroll steps
 *   one row per 100 ms frame (6400 ms cycle); its rows ghost-fade through
 *   Bayer near the top/bottom viewport edges (TEXTURE), the bottom row dims
 *   during the last 100 ms before the wrap (anticipation), and the ROW
 *   readout lags 100 ms with the progress bar staggered 100 ms behind it.
 *   All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define CHAOS_SEED   0x5EEDu   /* fixed LCG seed: identical replay each frame */
#define CHAOS_MAX    4000u     /* step window before wrap */
#define CHAOS_CYCLE_MS 24000u  /* eased reveal cycle */
#define PASCAL_TOP   12        /* first field row */
#define PASCAL_ROWS  32        /* rows on screen */
#define PASCAL_PITCH 3         /* px per row: 2 lit + 1 gap */
#define PASCAL_CYCLE_MS 6400u  /* 64 rows x 100 ms scroll cycle */

/* Triangle the chaos game lives in: apex up, base just above the labels. */
static const int TRI_X[3] = {32, 6, 58};
static const int TRI_Y[3] = {14, 98, 98};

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

/* Eased chaos-game step count at cycle time cyc. */
static uint32_t step_at(uint32_t cyc) {
    return (uint32_t)((CHAOS_MAX *
        (uint32_t)ease_in_out((int)(cyc * 256u / CHAOS_CYCLE_MS))) / 256u);
}

/* Left half: chaos game replayed from the seed up to the current step. */
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CHAOS_CYCLE_MS;
    uint32_t step = step_at(cyc);
    /* follow-through: the PTS value lags 100 ms behind the reveal */
    uint32_t step_lag = step_at(cyc > 100u ? cyc - 100u : 0u);
    /* follow-through: the field materializes through Bayer over the first
     * 200 ms of each cycle */
    int fade = 16;
    if (cyc < 200u) fade = (ease_out((int)(cyc * 256u / 200u)) * 16) / 256;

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
        if (fade >= 16) kso_px(c, x, y, true);
        else px_fade(c, x, y, fade);
    }
    /* cursor box on the newest point; anticipation: shrinks from 5x5 to
     * 3x3 during the last 100 ms of the cycle, before the wrap */
    if (cyc >= CHAOS_CYCLE_MS - 100u) kso_rect(c, x - 1, y - 1, 3, 3, true);
    else kso_rect(c, x - 2, y - 2, 5, 5, true);

    kso_hline(c, 2, 104, 60, true);
    /* SUPPORT stagger: readouts re-reveal 100 ms apart at the cycle start */
    if (cyc >= 100u) {
        char b[5];
        decn(b, step_lag, 4);
        kso_draw_text(c, 4, 110, "PTS", true);
        kso_draw_text(c, 28, 110, b, true);
    }
    if (cyc >= 200u) {
        kso_draw_text(c, 4, 118, "MAX", true);
        kso_draw_text(c, 28, 118, "4000", true);
    }
}

/* Right half: Pascal's triangle mod 2, rows scrolled by now_ms. */
static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % PASCAL_CYCLE_MS;
    uint32_t row0 = cyc / 100u;                 /* one row per 100 ms frame */
    /* follow-through: the ROW readout lags 100 ms */
    uint32_t row0_lag = ((s->now_ms - 100u) % PASCAL_CYCLE_MS) / 100u;

    kso_draw_text_centered(c, 32, 2, "PASCAL%2", true);

    for (int j = 0; j < PASCAL_ROWS; j++) {
        int n = (int)((row0 + (uint32_t)j) % 64u);
        int y = PASCAL_TOP + j * PASCAL_PITCH;
        int x0 = 32 - (n + 1) / 2;         /* centred row, at most 64 px wide */
        /* TEXTURE: viewport edge fade — rows near the top/bottom ghost
         * through Bayer so the scroll has organic edges */
        int edge = j < PASCAL_ROWS - 1 - j ? j : PASCAL_ROWS - 1 - j;
        int level = 6 + edge * 2;
        if (level > 16) level = 16;
        /* anticipation: the bottom row dims during the last 100 ms before
         * the scroll wraps */
        if (cyc >= PASCAL_CYCLE_MS - 100u && j == PASCAL_ROWS - 1) level -= 4;
        if (level < 0) level = 0;
        for (int k = 0; k <= n; k++) {
            if ((k & ~n) == 0) {           /* k's bits are a subset of n's */
                px_fade(c, x0 + k, y, level);
                px_fade(c, x0 + k, y + 1, level);
            }
        }
    }

    kso_hline(c, 2, 110, 60, true);
    /* SUPPORT stagger: ROW readout at +100 ms, progress bar at +200 ms */
    if (cyc >= 100u) {
        char r[3];
        decn(r, (row0_lag + (uint32_t)(PASCAL_ROWS - 1)) % 64u, 2);
        kso_draw_text(c, 15, 116, "ROW", true);
        kso_draw_text(c, 33, 116, r, true);
    }
    if (cyc >= 200u) {
        int w = (int)((row0 * 46u) / 64u);      /* scroll progress */
        kso_rect(c, 9, 122, 46, 5, true);
        if (w > 0) kso_fill_rect(c, 10, 123, w, 3, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
