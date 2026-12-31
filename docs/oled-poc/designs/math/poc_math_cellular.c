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
 */
#include "oled_canvas.h"

#define CA_TOP    12          /* y of row 0 */
#define CA_MAXR   96          /* rows 0..96 -> y 12..108, bounded per frame */
#define CA_ROW_MS 25u         /* ms per revealed row; loops every 97 rows */
#define CA_N      64          /* cells per row, one pixel each */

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

/* Recompute rows 0..shown from the center seed and paint them. */
static void ca_field(kso_canvas_t *c, uint8_t rule, uint32_t shown, int mark_x) {
    uint8_t prev[CA_N], cur[CA_N];
    for (int i = 0; i < CA_N; i++) prev[i] = 0;
    prev[CA_N / 2] = 1;                              /* single center seed */
    for (int i = 0; i < CA_N; i++) {
        if (prev[i]) kso_px(c, i, CA_TOP, true);
    }
    int rows = (int)shown;
    if (rows > CA_MAXR) rows = CA_MAXR;
    for (int r = 1; r <= rows; r++) {
        ca_step(prev, cur, rule);
        int y = CA_TOP + r;
        for (int i = 0; i < CA_N; i++) {
            if (cur[i]) kso_px(c, i, y, true);
        }
        for (int i = 0; i < CA_N; i++) prev[i] = cur[i];
    }
    /* cursor dash marking the newest row, at this half's edge */
    int yn = CA_TOP + rows;
    for (int i = 0; i < 5; i++) kso_px(c, mark_x + i, yn, true);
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
    uint32_t shown = (s->now_ms / CA_ROW_MS) % (uint32_t)(CA_MAXR + 1);

    kso_draw_text_centered(c, 32, 2, "WOLFRAM 30", true);
    kso_hline(c, 0, 10, (int)KSO_WIDTH, true);

    ca_field(c, 30u, shown, 0);

    kso_hline(c, 0, 110, (int)KSO_WIDTH, true);
    /* rule 30 as eight bit boxes, MSB on the left */
    for (int i = 0; i < 8; i++) {
        int x = 8 + i * 6;
        if ((30u >> (7 - i)) & 1u) kso_fill_rect(c, x, 112, 5, 5, true);
        else kso_rect(c, x, 112, 5, 5, true);
    }
    char row[4];
    dec3(row, shown);
    kso_draw_text(c, 2, 120, "ROW ", true);
    kso_draw_text(c, 26, 120, row, true);
    kso_draw_text(c, 44, 120, "/96", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t shown = (s->now_ms / CA_ROW_MS) % (uint32_t)(CA_MAXR + 1);

    kso_draw_text_centered(c, 32, 2, "RULE 110", true);
    /* generation progress bar under the header */
    int w = (int)(shown * 62u / (uint32_t)(CA_MAXR + 1));
    kso_rect(c, 0, 9, (int)KSO_WIDTH, 3, true);
    if (w > 0) kso_fill_rect(c, 1, 10, w, 1, true);

    ca_field(c, 110u, shown, 59);

    kso_hline(c, 0, 110, (int)KSO_WIDTH, true);
    kso_draw_text_centered(c, 32, 112, "01101110", true);
    char buf[8];
    buf[0] = 'R'; buf[1] = 'O'; buf[2] = 'W'; buf[3] = ' ';
    dec3(buf + 4, shown);
    buf[7] = '\0';
    kso_draw_text_centered(c, 32, 120, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
