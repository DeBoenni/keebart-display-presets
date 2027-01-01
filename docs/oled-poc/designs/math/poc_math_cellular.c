// Animation: always
/*
 * PoC 919 - "Cellular Automata" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the frame is a pure function of (state, now_ms). Two 1-D
 * Wolfram automata grow from a single center seed; every row is recomputed
 * from row 0 each frame (bounded at 96 rows, no state carried across
 * frames), and now_ms reveals rows top to bottom, so the pattern visibly
 * "types itself" and loops every 97 rows.
 *
 * Left:  Rule 30 (0b00011110), full-width rows, a cursor dash on the newest
 *        row at the left edge, the rule drawn as eight bit boxes, and a
 *        ROW nnn/96 counter.
 * Right: Rule 110 (0b01101110) under a "RULE 110" header with a generation
 *        progress bar, cursor dash on the newest row at the right edge,
 *        the rule in binary text and a ROW nnn counter.
 *
 * Motion: rows land one per 100 ms frame (quantized); the growth front is
 *   the HERO and keeps its linear crawl (continuous loop), but the cursor
 *   dash lands with an ease-out length pulse plus a 1 px sine bob, older
 *   rows ghost-fade through the Bayer matrix by age (TEXTURE / trailing
 *   follow-through), and the 97-row wrap is a 100 ms ease-in Bayer fade-out
 *   (anticipation) into a 100 ms ease-out fade-in. SUPPORT: the eight rule
 *   bit boxes re-reveal staggered 100 ms apart (capped at 500 ms) at each
 *   cycle start, and the ROW counters lag one row (100 ms follow-through).
 */
#include "oled_canvas.h"

#define CA_TOP    12          /* y of row 0 */
#define CA_MAXR   96          /* rows 0..96 -> y 12..108, bounded per frame */
#define CA_ROW_MS 100u        /* ms per revealed row: 1 row per 100 ms frame */
#define CA_CYCLE_MS ((CA_MAXR + 1u) * CA_ROW_MS)   /* 9700 ms wrap cycle */
#define CA_N      64          /* cells per row, one pixel each */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* t in [0,256] -> [0,256], accelerating away (exits, fade-outs). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* One CA step: cell i reads (left, center, right), outside the row = 0. */
static void ca_step(const uint8_t *prev, uint8_t *cur, uint8_t rule) {
    for (int i = 0; i < CA_N; i++) {
        int l = (i > 0) ? prev[i - 1] : 0;
        int m = prev[i];
        int r = (i < CA_N - 1) ? prev[i + 1] : 0;
        int pat = (l << 2) | (m << 1) | r;          /* pattern index 0..7 */
        cur[i] = (uint8_t)((rule >> pat) & 1u);
    }
}

/* Recompute rows 0..shown from the center seed and paint them. Rows ghost-
 * fade through the Bayer matrix by age (newest solid, oldest ~half density)
 * and the whole field dims with `fade` around the cycle wrap. The cursor
 * dash on the newest row lands with an ease-out length pulse and a 1 px
 * sine bob (arc), and retracts during the wrap anticipation. */
static void ca_field(kso_canvas_t *c, uint8_t rule, uint32_t now_ms, int mark_x) {
    uint32_t cyc = now_ms % CA_CYCLE_MS;
    uint32_t shown = cyc / CA_ROW_MS;
    int rows = (int)shown;
    if (rows > CA_MAXR) rows = CA_MAXR;

    /* wrap crossfade: ease-in fade-out over the last 100 ms (anticipation
     * of the restart), ease-out fade-in over the first 100 ms */
    int fade = 16;
    if (cyc >= CA_CYCLE_MS - 100u) {
        fade = 16 - (ease_in((int)((cyc - (CA_CYCLE_MS - 100u)) * 256u / 100u)) * 16) / 256;
    } else if (cyc < 100u) {
        fade = (ease_out((int)(cyc * 256u / 100u)) * 16) / 256;
    }

    uint8_t prev[CA_N], cur[CA_N];
    for (int i = 0; i < CA_N; i++) prev[i] = 0;
    prev[CA_N / 2] = 1;                              /* single center seed */
    for (int i = 0; i < CA_N; i++) {
        if (prev[i]) px_fade(c, i, CA_TOP, fade);
    }
    for (int r = 1; r <= rows; r++) {
        ca_step(prev, cur, rule);
        int y = CA_TOP + r;
        /* age fade: newest row solid, oldest row ~half density (texture) */
        int age = rows - r;
        int alevel = 16 - (age * 8) / CA_MAXR;
        int level = (alevel * fade) / 16;
        for (int i = 0; i < CA_N; i++) {
            if (cur[i]) px_fade(c, i, y, level);
        }
        for (int i = 0; i < CA_N; i++) prev[i] = cur[i];
    }
    /* cursor dash marking the newest row, at this half's edge: eased landing
     * pulse (2 -> 5 px over 200 ms so it reads at 10 fps) plus a 1 px sine
     * bob; during the wrap anticipation it retracts to 2 px (counter-move) */
    int row_prog = (int)((cyc % 200u) * 256u / 200u);
    int dash = 2 + (3 * ease_out(row_prog)) / 256;
    if (cyc >= CA_CYCLE_MS - 100u) dash = 2;
    int bob = (kso_sin32((uint32_t)(row_prog / 8)) * 1) / 127;
    int yn = CA_TOP + rows + bob;
    for (int i = 0; i < dash; i++) px_fade(c, mark_x + i, yn, fade);
}

/* Zero-padded three-digit decimal, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CA_CYCLE_MS;
    uint32_t shown = cyc / CA_ROW_MS;

    kso_draw_text_centered(c, 32, 2, "WOLFRAM 30", true);
    kso_hline(c, 0, 10, (int)KSO_WIDTH, true);

    ca_field(c, 30u, s->now_ms, 0);

    kso_hline(c, 0, 110, (int)KSO_WIDTH, true);
    /* rule 30 as eight bit boxes, MSB on the left; SUPPORT layer re-reveals
     * staggered 100 ms per box at each cycle start, capped at 500 ms */
    for (int i = 0; i < 8; i++) {
        int st = i * 100;
        if (st > 500) st = 500;
        if (cyc < (uint32_t)st) continue;
        int x = 8 + i * 6;
        if ((30u >> (7 - i)) & 1u) kso_fill_rect(c, x, 112, 5, 5, true);
        else kso_rect(c, x, 112, 5, 5, true);
    }
    /* ROW counter lags one row (100 ms follow-through behind the front) */
    char row[4];
    dec3(row, shown > 0u ? shown - 1u : 0u);
    kso_draw_text(c, 2, 120, "ROW ", true);
    kso_draw_text(c, 26, 120, row, true);
    kso_draw_text(c, 44, 120, "/96", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cyc = s->now_ms % CA_CYCLE_MS;
    uint32_t shown = cyc / CA_ROW_MS;

    kso_draw_text_centered(c, 32, 2, "RULE 110", true);
    /* generation progress bar under the header (telemetry: stays linear) */
    int w = (int)(shown * 62u / (uint32_t)(CA_MAXR + 1));
    kso_rect(c, 0, 9, (int)KSO_WIDTH, 3, true);
    if (w > 0) kso_fill_rect(c, 1, 10, w, 1, true);

    ca_field(c, 110u, s->now_ms, 59);

    kso_hline(c, 0, 110, (int)KSO_WIDTH, true);
    kso_draw_text_centered(c, 32, 112, "01101110", true);
    char buf[8];
    buf[0] = 'R'; buf[1] = 'O'; buf[2] = 'W'; buf[3] = ' ';
    dec3(buf + 4, shown > 0u ? shown - 1u : 0u);   /* same 100 ms lag */
    buf[7] = '\0';
    kso_draw_text_centered(c, 32, 120, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
