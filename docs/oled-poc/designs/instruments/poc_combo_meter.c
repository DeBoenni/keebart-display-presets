// Animation: always
/*
 * PoC 310 — "Combo Meter" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. The charge comes from the press counters and
 * is faded by the silence since last_press_ms, so it is a pure function of the
 * snapshot. The session best is the only value the renderer keeps: it follows
 * the combo upward, keeps a NEW mark for BEST_HOLD_MS, and is cleared only after
 * BEST_RESET_MS of silence. That threshold is more than three times the hold
 * window, so the mark is always drawn before the value can go away.
 *
 * Left:  charge tube filled from the floor, segment ticks that light as the
 *        charge passes, a spark riding the empty part, BURST/IDLE caption.
 * Right: combo at 3x, session best, horizontal decay bar, WPM at 2x with its
 *        run gauge, eight burst pips, session keys.
 *
 * Motion: easing family = ease-out for the charge tube (300 ms into each new
 *         level); continuous loops stay linear per spec. HERO = charge tube;
 *         SUPPORT = decay bar (Bayer-dithered leading edge) and burst pips
 *         (staggered 100 ms, cap 500 ms, next pip breathing via dither);
 *         TEXTURE = spark (sine glide). Anticipation: a fresh press dips the
 *         charge 1 px for 100 ms before it rises. All durations are multiples
 *         of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the charge tube; fades use 4x4 Bayer ordered dithering.
 * All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define CHARGE_MAX    64
#define CHARGE_FLOOR  8      /* charge of a fresh run, so the tube is never dead */
#define DECAY_MS      2200u  /* silence that fades the charge to nothing */
#define BURST_MS      1200u  /* silence that still reads as a burst in progress */
#define BEST_HOLD_MS  1200u  /* how long the session best keeps its NEW mark */
#define BEST_RESET_MS 4000u  /* silence that clears the session best */

#define TUBE_X 16
#define TUBE_Y 14
#define TUBE_W 28
#define TUBE_H 92

static uint32_t g_best;      /* session best combo */
static uint32_t g_best_ms;   /* now_ms when the best last advanced */

/* Silence since the last press, saturated at one minute: a press stamped after
   now_ms (clock jump) reads as idle instead of as an endless burst. */
static uint32_t silence_ms(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 60000u;
    uint32_t d = s->now_ms - s->last_press_ms;
    return d > 60000u ? 60000u : d;
}

/* Press-derived base charge, 8..64: the session total fills the tube once per
   hundred presses and repeats from the floor. */
static int base_charge(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    return CHARGE_FLOOR + (int)(total % 100u) * (CHARGE_MAX - CHARGE_FLOOR) / 100;
}

/* 100 right after a press, 0 once DECAY_MS of silence have passed. */
static int decay_percent(const kso_state_t *s) {
    uint32_t quiet = silence_ms(s);
    if (quiet >= DECAY_MS) return 0;
    return (int)((DECAY_MS - quiet) * 100u / DECAY_MS);
}

/* 0..8 bursts for the pip row: wpm plus how fresh the last key still is. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;
    uint32_t quiet = silence_ms(s);
    if (quiet < BURST_MS) e += 1 + (int)((BURST_MS - quiet) / 300u);
    return e > 8 ? 8 : e;
}

static void best_track(const kso_state_t *s, int combo) {
    if (silence_ms(s) >= BEST_RESET_MS) {
        g_best = 0u;   /* quiet for longer than the hold: the run is over */
        return;
    }
    if ((uint32_t)combo > g_best) {
        g_best = (uint32_t)combo;
        g_best_ms = s->now_ms;
    }
}

static int charge_disp;      /* eased tube fill, px */
static int charge_from;
static int charge_target;
static uint32_t charge_start;
static bool charge_primed;

/* Charge tube easing: 300 ms ease-out into each new level, so the column
 * rises with weight instead of jumping when the decay curve moves. */
static int charge_eased(const kso_state_t *s, int target) {
    if (!charge_primed) {
        charge_primed = true;
        charge_disp = target;
        charge_from = target;
        charge_target = target;
        charge_start = s->now_ms;
    }
    if (target != charge_target) {
        charge_from = charge_disp;
        charge_target = target;
        charge_start = s->now_ms;
    }
    uint32_t el = s->now_ms - charge_start;
    if (el >= 300u) charge_disp = charge_target;
    else charge_disp = charge_from + (charge_target - charge_from) *
                       ease_out((int)(el * 256u / 300u)) / 256;
    return charge_disp;
}

/* Up to four digits of v, scaled by `scale` and centred on cx. */
static void draw_num(kso_canvas_t *c, int cx, int y, int v, int scale) {
    char rev[4];
    int n = 0;
    if (v < 0) v = 0;
    if (v > 9999) v = 9999;
    if (v == 0) rev[n++] = '0';
    while (v > 0 && n < 4) {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    int x0 = cx - (n * 6 - 1) * scale / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)rev[n - 1 - i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int burst = silence_ms(s) < BURST_MS;
    int target = base_charge(s) * decay_percent(s) / 100 * (TUBE_H - 4) / CHARGE_MAX;
    int fh = charge_eased(s, target);
    /* Anticipation: a fresh press dips the charge 1 px for 100 ms before it
     * rises to the new level. */
    if (silence_ms(s) < 100u && fh > 1) fh -= 1;
    int fill_top = TUBE_Y + TUBE_H - 2 - fh;

    kso_draw_text_centered(c, 32, 2, "CHARGE", true);
    kso_rect(c, TUBE_X, TUBE_Y, TUBE_W, TUBE_H, true);
    if (fh > 0) kso_fill_rect(c, TUBE_X + 2, fill_top, TUBE_W - 4, fh, true);

    /* segment ticks: a long mark once the charge has passed the segment, a stub
       while the segment is still empty */
    for (int i = 0; i < 7; i++) {
        int ty = TUBE_Y + 10 + i * 11;
        int passed = ty >= fill_top;
        kso_hline(c, TUBE_X - (passed ? 5 : 3), ty, passed ? 5 : 3, true);
        kso_hline(c, TUBE_X + TUBE_W + 1, ty, passed ? 3 : 1, true);
    }

    /* spark riding the empty part above the fill: sine glide, eased at the
     * ends, instead of a linear sawtooth */
    int spark = TUBE_Y + 2 + (kso_sin32(t / 60u) + 127) * 14 / 254;
    if (spark >= fill_top) spark = fill_top - 2;
    if (spark < TUBE_Y + 2) spark = TUBE_Y + 2;
    kso_hline(c, TUBE_X + 9, spark, 10, true);
    kso_px(c, TUBE_X + 8, spark, true);
    kso_px(c, TUBE_X + 19, spark, true);

    /* floor plate, then the caption: BURST while keys keep landing */
    kso_hline(c, TUBE_X, TUBE_Y + TUBE_H + 3, TUBE_W, true);
    if (burst && ((t / 100u) & 1u) == 0u) {
        kso_hline(c, TUBE_X + 4, TUBE_Y + TUBE_H + 6, TUBE_W - 8, true);
    }
    if (burst) kso_fill_round_rect(c, 8, 114, 48, 12, 4, true);
    else kso_round_rect(c, 8, 114, 48, 12, 4, true);
    kso_draw_text_centered(c, 32, 117, burst ? "BURST" : "IDLE", !burst);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t total = s->left_presses + s->right_presses;
    int decay = decay_percent(s);
    int combo = decay == 0 ? 0 : (total > 999u ? 999 : (int)total);
    int energy = energy_of(s);

    best_track(s, combo);
    /* the NEW mark lives for BEST_HOLD_MS, well inside BEST_RESET_MS, so it is
       always drawn at least once before the reset clears the value */
    int fresh = g_best != 0u && (s->now_ms - g_best_ms) <= BEST_HOLD_MS;

    kso_draw_text_centered(c, 32, 2, "COMBO", true);
    draw_num(c, 32, 11, combo, 3);

    kso_draw_text(c, 2, 35, "BEST", true);
    if (g_best == 0u) kso_draw_text(c, 38, 35, "--", true);
    else draw_num(c, 40, 35, (int)g_best, 1);
    if (fresh && ((t / 200u) & 1u)) kso_fill_rect(c, 54, 34, 7, 9, true);

    /* decay bar: the burst fades out over DECAY_MS of silence */
    kso_draw_text(c, 2, 47, "DECAY", true);
    draw_num(c, 52, 47, decay, 1);
    kso_rect(c, 2, 57, 60, 9, true);
    int bw = decay * 56 / 100;
    if (bw > 0) {
        /* solid core plus a Bayer-dithered leading edge, so the bar melts
         * instead of ending on a hard column */
        int solid = bw > 2 ? bw - 2 : bw;
        kso_fill_rect(c, 4, 59, solid, 5, true);
        for (int j = 0; j < 5; j++) {
            for (int i = solid; i < bw && i < 56; i++) {
                if (dither_on(4 + i, 59 + j, 16 - (i - solid) * 8)) {
                    kso_px(c, 4 + i, 59 + j, true);
                }
            }
        }
    }

    /* eight burst pips: lit by energy, staggered 100 ms per pip (cap 500 ms);
     * the next pip breathes via Bayer dither instead of a hard blink */
    uint32_t quiet = silence_ms(s);
    for (int i = 0; i < 8; i++) {
        int x = 1 + i * 8;
        uint32_t delay = (uint32_t)(i < 5 ? i : 5) * 100u;
        int lit = i < energy && quiet >= delay;
        if (lit) kso_fill_rect(c, x, 70, 6, 6, true);
        else kso_rect(c, x, 70, 6, 6, true);
        if (i == energy && energy > 0 && quiet >= delay) {
            int op = 8 + (kso_sin32(t / 100u) + 127) * 8 / 254;
            for (int j = 0; j < 6; j++) {
                for (int k = 0; k < 6; k++) {
                    if (dither_on(x + k, 70 + j, op)) kso_px(c, x + k, 70 + j, true);
                }
            }
        }
    }

    kso_draw_text(c, 2, 82, "WPM", true);
    draw_num(c, 50, 80, (int)s->wpm, 2);
    kso_draw_text(c, 2, 100, "KEYS", true);
    draw_num(c, 52, 100, (int)total, 1);

    /* run gauge under the counters: the same wpm, drawn as a bar */
    int wb = (int)s->wpm / 2;
    if (wb > 56) wb = 56;
    kso_rect(c, 2, 112, 60, 9, true);
    if (wb > 0) kso_fill_rect(c, 4, 114, wb, 5, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
