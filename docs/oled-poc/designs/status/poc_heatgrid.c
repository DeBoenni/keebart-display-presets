// Animation: balanced
/*
 * PoC 30 — "Press Heat Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: cells crossfade to their new heat bucket on an eased curve
 * whenever the session total passes a cell's hash value, then the grid holds
 * still. Every cell owns a fixed hash byte and darkens as the session press
 * total passes that value, which gives a per-cell heat level with no per-cell
 * storage.
 *
 * Left:  6x8 cell grid, four shade buckets from centre dot to solid.
 * Right: session total, shade legend, hottest cell, L/R split bar.
 *
 * Motion: ease-out family for every transition; no linear motion (no
 *         continuous loops in this design).
 *         Hero:    the heating cells — when a cell's bucket changes it
 *                  crossfades from the old shade to the new one through
 *                  complementary Bayer dither densities over 300 ms, on a
 *                  100 ms stagger by column (500 ms cap).
 *         Support: the hottest-cell readout holds the previous value until
 *                  100 ms after the grid settles (follow-through); the L/R
 *                  split bar eases its left fill over 300 ms (with a 100 ms
 *                  anticipation retract) and renders the right share as
 *                  Bayer dither density.
 *         Texture: none — the grid holds still between presses (restraint).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define COLS 6
#define ROWS 8
#define CELL_W 9
#define CELL_H 12
#define CELL_DX 10
#define CELL_DY 14
#define GRID_X 2
#define GRID_Y 4

#define HEAT_FADE_MS    300u
#define HEAT_STAGGER_MS 100u
#define HEAT_SETTLE_MS  800u   /* stagger (max 400) + fade (300) + margin */
#define BAR_MS          300u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Generic eased value track: 100 ms anticipation counter-move, then an
 * ease-out approach to the target over dur_ms. */
typedef struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} ease_track_t;

static int ease_track(ease_track_t *tr, int target, uint32_t now_ms, uint32_t dur_ms) {
    if (tr->primed == 0u || tr->target != target) {
        tr->from = tr->primed ? tr->shown : target;
        tr->target = target;
        tr->ms = now_ms;
        tr->primed = 1u;
    }
    uint32_t age = now_ms - tr->ms;
    int dir = (target > tr->from) ? 1 : (target < tr->from ? -1 : 0);
    int start = tr->from - dir;
    int shown;
    if (age < 100u) {
        shown = start;
    } else {
        uint32_t t = age - 100u;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

/* Fixed per-cell byte; its value decides when the cell heats up. */
static uint32_t cell_hash(int idx) {
    uint32_t n = (uint32_t)idx * 2654435761u + 0x9E3779B9u;
    n ^= n >> 15;                          /* mix so neighbouring cells decorrelate */
    n *= 2246822519u;
    n ^= n >> 13;
    return (n >> 8) & 0xFFu;
}

/* Shade bucket 0..3 for one cell at the given session press total. */
static int cell_bucket(int idx, uint32_t presses) {
    uint32_t h = cell_hash(idx);
    uint32_t span = presses * 5u;          /* one press lifts five hash points */
    if (span <= h * 3u) return 0;          /* untouched */
    if (span <= h * 6u) return 1;          /* outline */
    if (span <= h * 12u) return 2;         /* outline with a core block */
    return 3;                              /* solid */
}

/* One cell drawn through a Bayer fade level (0..16) so buckets can
 * crossfade. Bucket 0 keeps a lone centre dot; bucket 3 fills inset by one
 * pixel so a fully hot grid still reads as separate cells. */
static void draw_cell(kso_canvas_t *c, int idx, int bucket, int level) {
    int x = GRID_X + (idx % COLS) * CELL_DX;
    int y = GRID_Y + (idx / COLS) * CELL_DY;
    if (level <= 0) return;
    if (bucket <= 0) {
        if (fade_hit(x + CELL_W / 2, y + CELL_H / 2, level)) {
            kso_px(c, x + CELL_W / 2, y + CELL_H / 2, true);
        }
        return;
    }
    if (bucket >= 3) {
        for (int j = 1; j < CELL_H - 1; j++) {
            for (int i = 1; i < CELL_W - 1; i++) {
                if (fade_hit(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
            }
        }
        return;
    }
    for (int i = 0; i < CELL_W; i++) {
        if (fade_hit(x + i, y, level)) kso_px(c, x + i, y, true);
        if (fade_hit(x + i, y + CELL_H - 1, level)) kso_px(c, x + i, y + CELL_H - 1, true);
    }
    for (int j = 0; j < CELL_H; j++) {
        if (fade_hit(x, y + j, level)) kso_px(c, x, y + j, true);
        if (fade_hit(x + CELL_W - 1, y + j, level)) kso_px(c, x + CELL_W - 1, y + j, true);
    }
    if (bucket == 2) {
        for (int j = 4; j < 8; j++) {
            for (int i = 3; i < 6; i++) {
                if (fade_hit(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
            }
        }
    }
}

/* Unsigned value as decimal text, NUL terminated, at most ten digits. */
static void fmt_u32(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
}

/* Press-total clock for the cell crossfades. */
static struct {
    uint32_t cur;
    uint32_t prev;
    uint32_t ms;
    uint8_t primed;
} heat;

static ease_track_t bar_trk;

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    if (heat.primed == 0u || heat.cur != presses) {
        heat.prev = heat.primed ? heat.cur : presses;
        heat.cur = presses;
        heat.ms = s->now_ms;
        heat.primed = 1u;
    }
    uint32_t age = s->now_ms - heat.ms;

    for (int i = 0; i < COLS * ROWS; i++) {
        int nb = cell_bucket(i, heat.cur);
        int ob = cell_bucket(i, heat.prev);
        if (nb == ob || age >= HEAT_SETTLE_MS) {
            draw_cell(c, i, nb, 16);
            continue;
        }
        /* Hero: crossfade old shade -> new shade through complementary
         * Bayer densities, staggered 100 ms by column (500 ms cap). */
        uint32_t start = (uint32_t)(i % COLS) * HEAT_STAGGER_MS;
        if (age < start) {
            draw_cell(c, i, ob, 16);
            continue;
        }
        uint32_t t = age - start;
        if (t > HEAT_FADE_MS) t = HEAT_FADE_MS;
        int p = ease_out((int)(t * 256u / HEAT_FADE_MS));
        draw_cell(c, i, ob, 16 - (p * 16) / 256);
        draw_cell(c, i, nb, (p * 16) / 256);
    }
    kso_draw_text_centered(c, 32, 117, "PRESS HEAT", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const char *const SHADE[4] = { "EMPTY", "LIGHT", "MEDIUM", "DENSE" };
    uint32_t presses = s->left_presses + s->right_presses;
    uint32_t age = heat.primed ? s->now_ms - heat.ms : 0u;
    /* Follow-through: the readout keeps the previous hottest cell until
     * 100 ms after the grid has settled. */
    uint32_t shown_presses = (heat.primed && age < HEAT_FADE_MS + 100u)
                           ? heat.prev : presses;
    int best = 0, best_idx = 0;
    for (int i = 0; i < COLS * ROWS; i++) {
        int b = cell_bucket(i, shown_presses);
        if (b > best) { best = b; best_idx = i; }
    }

    kso_draw_text_centered(c, 32, 2, "HEAT GRID", true);
    kso_hline(c, 2, 11, 60, true);

    char num[12];
    fmt_u32(num, presses);
    kso_draw_text(c, 3, 15, "TOTAL", true);
    kso_draw_text(c, 61 - kso_text_width(num), 15, num, true);
    kso_hline(c, 2, 26, 60, true);

    /* legend, densest swatch first */
    kso_fill_rect(c, 4, 31, 9, 9, true);
    kso_draw_text(c, 18, 32, "DENSE", true);
    kso_rect(c, 4, 43, 9, 9, true);
    kso_fill_rect(c, 7, 46, 3, 3, true);
    kso_draw_text(c, 18, 44, "MEDIUM", true);
    kso_rect(c, 4, 55, 9, 9, true);
    kso_draw_text(c, 18, 56, "LIGHT", true);
    kso_hline(c, 2, 70, 60, true);

    char cell[8];
    cell[0] = 'R';
    cell[1] = (char)('1' + best_idx / COLS);
    cell[2] = 'C';
    cell[3] = (char)('1' + best_idx % COLS);
    cell[4] = '\0';
    kso_draw_text_centered(c, 32, 74, "HOTTEST", true);
    kso_draw_text_centered(c, 32, 86, cell, true);
    kso_draw_text_centered(c, 32, 96, SHADE[best], true);

    /* Split bar: the left share eases toward its target (with a 100 ms
     * anticipation retract); the right share is Bayer dither density. */
    kso_draw_text_centered(c, 32, 108, "L/R SPLIT", true);
    int target_lw = 0;
    if (presses != 0u) target_lw = (int)(s->left_presses * 58u / presses);
    int lw = ease_track(&bar_trk, target_lw, s->now_ms, BAR_MS);
    kso_rect(c, 2, 116, 60, 8, true);
    if (lw > 0) kso_fill_rect(c, 3, 117, lw, 6, true);
    int right_level = 0;
    if (presses != 0u) {
        right_level = (int)((presses - s->left_presses) * 16u / presses);
    }
    for (int x = 3 + lw; x < 61; x++) {
        for (int y = 117; y < 123; y++) {
            if (fade_hit(x, y, right_level)) kso_px(c, x, y, true);
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
