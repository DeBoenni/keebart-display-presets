// Animation: balanced
/*
 * PoC — "Split-Flap Counter" (OLED 64x128, Sofle Choc Pro).
 *
 * Solari-board telemetry: every value lives on a split-flap card — rounded
 * frame, hinge seam across the middle, 2x-scaled glyph cut into a top flap
 * and a fixed bottom half. Balanced mode: idle frames are cheap (every card
 * sits settled), and each key press kicks a 600 ms three-phase flip on the
 * ones card — the old glyph sinks into the seam, the flap reads edge-on,
 * then the new glyph rises back out — while the bottom half lags on the old
 * glyph and settles last. The 200 ms phases guarantee the flip phase changes
 * within any 300 ms window. The separators are 1-bit sweep bars so the board
 * still ticks between presses: press-recency on the left, seconds on the
 * right (both pure now_ms math, deterministic), plus a 500 ms blink dot on
 * the left key chip.
 *
 * Left:  KEYS label, six cards for the total press count (two rows of
 *        three, reading order), per-half L/R counters, last-key chip.
 * Right: three WPM cards, five uptime cards (MM:SS from now_ms), a wide
 *        layer-name card, and a TYPING/IDLE caption pill.
 */
#include "oled_canvas.h"

/* 2x-scaled 5x7 glyph at (x,y), clipped to scaled rows [r0,r1) of 14. */
static void glyph2x_rows(kso_canvas_t *c, int x, int y, char ch, int r0, int r1) {
    if (r0 >= r1) return;
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 7; row++) {
            if ((bits & (uint8_t)(1u << row)) == 0u) continue;
            for (int s = 2 * row; s < 2 * row + 2; s++) {
                if (s >= r0 && s < r1) kso_hline(c, x + col * 2, y + s, 2, true);
            }
        }
    }
}

/* Split-flap card for one glyph. e = ms since the value last changed;
 * e < 600 runs the three-phase flip (200 ms per phase, so the visible phase
 * always changes within 300 ms), otherwise the card sits settled on new_ch. */
static void flap_digit_card(kso_canvas_t *c, int x, int y, int w, int h,
                            char new_ch, char old_ch, uint32_t e) {
    kso_round_rect(c, x, y, w, h, 3, true);
    int dx = x + (w - 10) / 2;
    int dy = y + (h - 14) / 2;
    int hinge = dy + 7;                        /* seam row = card midline */
    kso_hline(c, x + 1, hinge, w - 2, true);
    if (e >= 600u) {                           /* settled: both halves on new */
        glyph2x_rows(c, dx, dy, new_ch, 0, 7);
        glyph2x_rows(c, dx, dy + 1, new_ch, 7, 14);
        return;
    }
    glyph2x_rows(c, dx, dy + 1, old_ch, 7, 14); /* bottom half lags on old */
    if (e < 200u) {
        int k = 7 - (int)(e * 7u / 200u);      /* phase 1: old sinks */
        glyph2x_rows(c, dx, dy, old_ch, 7 - k, 7);
    } else if (e < 400u) {
        kso_fill_rect(c, x + 2, hinge - 1, w - 4, 2, true); /* phase 2: edge-on */
    } else {
        int k = 1 + (int)((e - 400u) * 7u / 200u); /* phase 3: new rises */
        glyph2x_rows(c, dx, dy, new_ch, 7 - k, 7);
    }
}

/* Centered "L 00120"-style line; count clipped to five digits. */
static void count_line(kso_canvas_t *c, char label, uint32_t v, int y) {
    char buf[8];
    buf[0] = label;
    buf[1] = ' ';
    v %= 100000u;
    for (int i = 6; i >= 2; i--) {
        buf[i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    buf[7] = '\0';
    kso_draw_text_centered(c, 32, y, buf, true);
}

/* Separator drawn as a 1-bit sweep bar: dotted track, 3 px solid fill (frac/1000). */
static void sweep_bar(kso_canvas_t *c, int x, int y, int w, uint32_t frac) {
    for (int i = 0; i < w; i += 2) kso_px(c, x + i, y + 1, true);
    kso_fill_rect(c, x, y, (int)(frac * (uint32_t)w / 1000u), 3, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 3, "KEYS", true);

    /* Total press count as six odometer cards, two rows of three. */
    uint32_t total = (s->left_presses + s->right_presses) % 1000000u;
    char d[6];
    uint32_t t = total;
    for (int i = 5; i >= 0; i--) {
        d[i] = (char)('0' + (t % 10u));
        t /= 10u;
    }
    uint32_t since = s->now_ms - s->last_press_ms;
    char old_ones = (char)('0' + ((total + 9u) % 10u));
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            int idx = row * 3 + col;
            bool ones = (idx == 5);             /* lowest card rides the flip */
            flap_digit_card(c, 3 + col * 20, 13 + row * 34, 18, 30, d[idx],
                            ones ? old_ones : d[idx], ones ? since : 1000u);
        }
    }

    /* Separator doubles as a press-recency sweep: refills over 1 s after a key. */
    sweep_bar(c, 4, 81, 56, since < 1000u ? since : 1000u);
    count_line(c, 'L', s->left_presses, 87);
    count_line(c, 'R', s->right_presses, 97);

    /* Last-key chip with a 500 ms blink dot so the board ticks while idle. */
    kso_round_rect(c, 2, 107, 60, 15, 3, true);
    kso_draw_text(c, 6, 111, "KEY", true);
    if (((s->now_ms / 500u) & 1u) == 0u) kso_fill_circle(c, 57, 114, 1, true);
    if (s->last_key[0]) {
        kso_draw_marquee_centered(c, 27, 32, 111, s->last_key, since, true);
    } else {
        kso_draw_text(c, 40, 111, "-", true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = s->now_ms - s->last_press_ms;

    /* WPM: three cards; the ones card flips on a fresh press. */
    kso_draw_text_centered(c, 32, 3, "WPM", true);
    char w[3] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
    };
    char old_ones = (char)('0' + ((s->wpm + 9u) % 10u));
    for (int col = 0; col < 3; col++) {
        bool ones = (col == 2);
        flap_digit_card(c, 3 + col * 20, 13, 18, 26, w[col],
                        ones ? old_ones : w[col], ones ? since : 1000u);
    }

    /* Uptime MM:SS from now_ms: five cards. */
    kso_draw_text_centered(c, 32, 44, "UPTIME", true);
    uint32_t sec = s->now_ms / 1000u;
    unsigned mm = (unsigned)((sec / 60u) % 100u);
    unsigned ss = (unsigned)(sec % 60u);
    char u[5] = {
        (char)('0' + mm / 10u),
        (char)('0' + mm % 10u),
        ':',
        (char)('0' + ss / 10u),
        (char)('0' + ss % 10u),
    };
    for (int col = 0; col < 5; col++) {
        flap_digit_card(c, col * 13, 54, 12, 24, u[col], u[col], 1000u);
    }

    /* Wide layer card: hinge ticks at the edges keep the text clean. */
    kso_round_rect(c, 2, 83, 60, 16, 3, true);
    kso_hline(c, 3, 91, 3, true);
    kso_hline(c, 58, 91, 3, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 8, 48, 87, lname, since, true);

    /* Caption separator doubles as a seconds sweep; pill shows typing vs idle. */
    sweep_bar(c, 4, 102, 56, s->now_ms % 1000u);
    if (since < 1000u) {
        kso_fill_round_rect(c, 11, 109, 42, 11, 3, true);
        kso_draw_text_centered(c, 32, 111, "TYPING", false);
    } else {
        kso_fill_round_rect(c, 15, 109, 34, 11, 3, true);
        kso_draw_text_centered(c, 32, 111, "IDLE", false);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
