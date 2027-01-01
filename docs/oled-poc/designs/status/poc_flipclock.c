// Animation: balanced
/*
 * PoC — "Split-Flap Counter" (OLED 64x128, Sofle Choc Pro).
 *
 * Solari-board telemetry: every value lives on a split-flap card — rounded
 * frame, hinge seam across the middle, 2x-scaled glyph cut into a top flap
 * and a fixed bottom half. Balanced mode: idle frames are cheap (every card
 * sits settled), and each key press kicks a 700 ms flip on every card whose
 * digit changed — a 100 ms anticipation dip, then three 200 ms phases (the
 * old glyph sinks into the seam on an ease-in, the flap reads edge-on, then
 * the new glyph rises back out on an ease-out) — while the bottom half lags
 * on the old glyph and settles last. Cards stagger 100 ms apart from the
 * ones card upward (500 ms cap). The separators are 1-bit sweep bars so the
 * board still ticks between presses: press-recency on the left, seconds on
 * the right (both pure now_ms math, deterministic), plus a Bayer-breathing
 * dot on the left key chip.
 *
 * Left:  KEYS label, six cards for the total press count (two rows of
 *        three, reading order), per-half L/R counters, last-key chip.
 * Right: three WPM cards, five uptime cards (MM:SS from now_ms), a wide
 *        layer-name card, and a TYPING/IDLE caption pill.
 *
 * Motion: ease-in for the sinking flap (accelerate away), ease-out for the
 *         rising flap and every entrance; linear only inside the continuous
 *         sweep bars (loops, per spec).
 *         Hero:    the flipping card — 100 ms anticipation dip, then the
 *                  three eased phases over 600 ms.
 *         Support: the card stagger (100 ms per card from the ones card up,
 *                  500 ms cap); the bottom half settling last (follow-
 *                  through); the caption pill Bayer-crossfading over 200 ms.
 *         Texture: the sweep bars and the breathing blink dot.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define FLAP_ANTIC_MS  100u
#define FLAP_PHASE_MS  200u
#define FLAP_TOTAL_MS  700u    /* 100 antic + 3 x 200 phases */
#define FLAP_STAGGER_MS 100u
#define PILL_FADE_MS   200u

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

/* t in [0,256] -> eased [0,256]: gentle start, fast end (spec ease-in). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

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

/* Split-flap card for one glyph. e = ms since the value last changed:
 * e < 100 dips 1 px (anticipation); 100..300 the old glyph sinks on an
 * ease-in; 300..500 the flap reads edge-on; 500..700 the new glyph rises
 * on an ease-out; >= 700 the card sits settled. The bottom half lags on
 * the old glyph until the settle (follow-through). */
static void flap_digit_card(kso_canvas_t *c, int x, int y, int w, int h,
                            char new_ch, char old_ch, uint32_t e) {
    kso_round_rect(c, x, y, w, h, 3, true);
    int dx = x + (w - 10) / 2;
    int dy = y + (h - 14) / 2;
    int hinge = dy + 7;                        /* seam row = card midline */
    kso_hline(c, x + 1, hinge, w - 2, true);
    if (e >= FLAP_TOTAL_MS) {                  /* settled: both halves on new */
        glyph2x_rows(c, dx, dy, new_ch, 0, 7);
        glyph2x_rows(c, dx, dy + 1, new_ch, 7, 14);
        return;
    }
    glyph2x_rows(c, dx, dy + 1, old_ch, 7, 14); /* bottom half lags on old */
    if (e < FLAP_ANTIC_MS) {
        /* Anticipation: the top flap dips 1 px before the flip starts. */
        glyph2x_rows(c, dx, dy + 1, old_ch, 0, 7);
        return;
    }
    if (e < FLAP_ANTIC_MS + FLAP_PHASE_MS) {
        /* Phase 1: old glyph sinks into the seam, accelerating (ease-in). */
        int p = ease_in((int)((e - FLAP_ANTIC_MS) * 256u / FLAP_PHASE_MS));
        int k = 7 - (p * 7) / 256;
        glyph2x_rows(c, dx, dy, old_ch, 7 - k, 7);
    } else if (e < FLAP_ANTIC_MS + 2u * FLAP_PHASE_MS) {
        kso_fill_rect(c, x + 2, hinge - 1, w - 4, 2, true); /* phase 2: edge-on */
    } else {
        /* Phase 3: new glyph rises out of the seam, decelerating (ease-out). */
        int p = ease_out((int)((e - FLAP_ANTIC_MS - 2u * FLAP_PHASE_MS)
                               * 256u / FLAP_PHASE_MS));
        int k = 1 + (p * 7) / 256;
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

/* Separator drawn as a 1-bit sweep bar: dotted track, solid fill whose
 * width follows an ease-out of the fraction (0..1000) instead of linear. */
static void sweep_bar(kso_canvas_t *c, int x, int y, int w, uint32_t frac) {
    for (int i = 0; i < w; i += 2) kso_px(c, x + i, y + 1, true);
    if (frac > 1000u) frac = 1000u;
    int p = ease_out((int)(frac * 256u / 1000u));
    kso_fill_rect(c, x, y, (w * p) / 256, 3, true);
}

/* Caption pill drawn through a Bayer fade level (0..16) for crossfades. */
static void pill_fade(kso_canvas_t *c, int x, int y, int w, int h,
                      const char *text, int level) {
    if (level <= 0) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (fade_hit(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
        }
    }
    kso_draw_text_centered(c, x + w / 2, y + 2, text, level < 8);
}

/* Blink-dot breathe level: 200 ms Bayer ramps on a 1000 ms period. */
static int breathe_level(uint32_t now_ms) {
    uint32_t ph = now_ms % 1000u;
    if (ph < 200u) return (int)(ph * 16u / 200u);
    if (ph < 500u) return 16;
    if (ph < 700u) return 16 - (int)((ph - 500u) * 16u / 200u);
    return 0;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 3, "KEYS", true);

    /* Total press count as six odometer cards, two rows of three. Cards
     * whose digit changed flip on a 100 ms stagger from the ones card up
     * (500 ms cap); cards still waiting show the previous digit settled. */
    uint32_t total = (s->left_presses + s->right_presses) % 1000000u;
    uint32_t old_total = total > 0u ? total - 1u : 0u;
    char d[6], od[6];
    uint32_t t = total, ot = old_total;
    for (int i = 5; i >= 0; i--) {
        d[i] = (char)('0' + (t % 10u));
        t /= 10u;
        od[i] = (char)('0' + (ot % 10u));
        ot /= 10u;
    }
    uint32_t since = s->now_ms - s->last_press_ms;
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 3; col++) {
            int idx = row * 3 + col;
            uint32_t delay = (uint32_t)(5 - idx) * FLAP_STAGGER_MS;
            uint32_t e;
            char new_ch = d[idx], old_ch = od[idx];
            if (d[idx] == od[idx] || since < delay) {
                e = 1000u;                 /* settled (on old == new digit) */
                new_ch = d[idx] == od[idx] ? d[idx] : od[idx];
                old_ch = new_ch;
            } else {
                e = since - delay;
            }
            flap_digit_card(c, 3 + col * 20, 13 + row * 34, 18, 30,
                            new_ch, old_ch, e);
        }
    }

    /* Separator doubles as a press-recency sweep: refills over 1 s after a
     * key, on an ease-out curve. */
    sweep_bar(c, 4, 81, 56, since < 1000u ? since : 1000u);
    count_line(c, 'L', s->left_presses, 87);
    count_line(c, 'R', s->right_presses, 97);

    /* Last-key chip with a Bayer-breathing dot so the board ticks while idle. */
    kso_round_rect(c, 2, 107, 60, 15, 3, true);
    kso_draw_text(c, 6, 111, "KEY", true);
    int level = breathe_level(s->now_ms);
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx * dx + dy * dy <= 1 && fade_hit(57 + dx, 114 + dy, level)) {
                kso_px(c, 57 + dx, 114 + dy, true);
            }
        }
    }
    if (s->last_key[0]) {
        kso_draw_marquee_centered(c, 27, 32, 111, s->last_key, since, true);
    } else {
        kso_draw_text(c, 40, 111, "-", true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = s->now_ms - s->last_press_ms;

    /* WPM: three cards; cards whose digit changed flip on the same stagger
     * rhythm as the left half (ones card first). */
    kso_draw_text_centered(c, 32, 3, "WPM", true);
    char w[3] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
    };
    uint32_t old_wpm = s->wpm > 0u ? s->wpm - 1u : 0u;
    char ow[3] = {
        (char)('0' + (old_wpm / 100u) % 10u),
        (char)('0' + (old_wpm / 10u) % 10u),
        (char)('0' + old_wpm % 10u),
    };
    for (int col = 0; col < 3; col++) {
        uint32_t delay = (uint32_t)(2 - col) * FLAP_STAGGER_MS;
        uint32_t e;
        char new_ch = w[col], old_ch = ow[col];
        if (w[col] == ow[col] || since < delay) {
            e = 1000u;
            new_ch = w[col] == ow[col] ? w[col] : ow[col];
            old_ch = new_ch;
        } else {
            e = since - delay;
        }
        flap_digit_card(c, 3 + col * 20, 13, 18, 26, new_ch, old_ch, e);
    }

    /* Uptime MM:SS from now_ms: five cards, settled (restraint: a constantly
     * flipping clock would compete with the press-driven hero cards). */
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

    /* Caption separator doubles as a seconds sweep; the pill Bayer-
     * crossfades between TYPING and IDLE over 200 ms at the boundary. */
    sweep_bar(c, 4, 102, 56, s->now_ms % 1000u);
    if (since < 1000u) {
        int level = since < PILL_FADE_MS ? (int)(since * 16u / PILL_FADE_MS) : 16;
        pill_fade(c, 11, 109, 42, 11, "TYPING", level);
    } else if (since < 1000u + PILL_FADE_MS) {
        uint32_t t = since - 1000u;
        pill_fade(c, 11, 109, 42, 11, "TYPING", 16 - (int)(t * 16u / PILL_FADE_MS));
        pill_fade(c, 15, 109, 34, 11, "IDLE", (int)(t * 16u / PILL_FADE_MS));
    } else {
        pill_fade(c, 15, 109, 34, 11, "IDLE", 16);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
