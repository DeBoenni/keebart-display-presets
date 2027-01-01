// Animation: balanced
/*
 * PoC 931 — "Half Balance Scale" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. The scale is a pure function of the state snapshot and now_ms; a
 * small sine rock keeps the mechanism alive without storing frame history.
 * Counter saturation keeps all ratio products small and integer-only.
 *
 * Left:  a pivoting beam, triangular fulcrum, two labeled hanging pans with
 *        original geometric weights, and compact decimal L/R counters. The
 *        heavier half sits lower; equal counts leave the beam level.
 * Right: a session receipt with total presses, ACTIVE/IDLE status and time
 *        since the last press, current WPM, and a horizontal L/R percentage
 *        bar. A moving tape-head dash provides a quiet live indicator.
 *
 * Motion: ease-in-out for the beam reposition (a move that stays on screen),
 *         ease-out for every entrance/fade; linear only inside the continuous
 *         ambient sine loops (rock, pan bob, receipt scan), which the spec
 *         reserves for loops.
 *         Hero:    the beam — on any L/R imbalance change it takes a 1-frame
 *                  (100 ms) anticipation dip against the new direction, then
 *                  eases to the new tilt over 300 ms (400 ms total).
 *         Support: the hanging pans bob on a slow sine; the L/R counters
 *                  cross-fade in 100 ms after the beam lands (follow-through).
 *         Texture: the receipt scan head and the bar's right-share Bayer
 *                  dither density — subliminal ambient life, never competing.
 *         Restraint: one hero beat per press, >= 200 ms of stillness after
 *         each settle; exactly one hero per frame.
 *         All durations are multiples of 100 ms (100/200/300/400/500 ms).
 */
#include "oled_canvas.h"

#define BAL_CAP        99999u
#define BAL_ACTIVE_MS  10000u
#define BAL_PIVOT_Y    34
#define BAL_PAN_W      16
#define BAL_PAN_H      9
#define BAL_BAR_X      4
#define BAL_BAR_Y      108
#define BAL_BAR_W      56
#define BAL_BAR_INNER  54

#define BAL_ANTIC_MS   100u   /* anticipation counter-move */
#define BAL_BEAM_MS    300u   /* eased reposition after the anticipation */
#define BAL_CNT_DELAY  500u   /* follow-through: counters start 100 ms after
                                 the beam lands (100 + 300 + 100) */
#define BAL_CNT_FADE   200u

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

/* Symmetric ease-in-out built on the half-sine: slow start, fast middle,
   slow settle. Maps t in [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;  /* half turn of the 32-step table */
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

static void draw_text_fade_centered(kso_canvas_t *c, int cx, int y,
                                    const char *text, int level) {
    draw_text_fade(c, cx - kso_text_width(text) / 2, y, text, level);
}

/* Original 8x5 weight silhouette, row-major and MSB-first. */
static const uint8_t BAL_WEIGHT[5] = {
    0x18, 0x3C, 0x7E, 0xFF, 0x7E
};

/* Saturate before multiplying so even absurd counters cannot overflow. */
static uint32_t bal_cap_keys(uint32_t v) {
    return v > BAL_CAP ? BAL_CAP : v;
}

/* Unsigned decimal into an 11-byte buffer; returns the first digit. */
static const char *bal_fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

static void bal_draw_u32_fade_centered(kso_canvas_t *c, int cx, int y,
                                       uint32_t v, int level) {
    char buf[11];
    draw_text_fade_centered(c, cx, y, bal_fmt_u32(buf, v), level);
}

/* Integer-scaled font for the two large receipt readings. */
static void bal_draw_scaled(kso_canvas_t *c, int x, int y,
                            const char *text, int scale) {
    for (int n = 0; text[n]; n++) {
        unsigned char u = (unsigned char)text[n];
        if (u < 32u || u > 126u) u = '?';
        for (int col = 0; col < 5; col++) {
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x + n * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static void bal_draw_scaled_centered(kso_canvas_t *c, int cx, int y,
                                     const char *text, int scale) {
    int width = kso_text_width(text) * scale;
    bal_draw_scaled(c, cx - width / 2, y, text, scale);
}

/* Use large digits while they fit, then fall back to the compact font. */
static void bal_draw_reading(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    const char *text = bal_fmt_u32(buf, v);
    int scale = kso_text_width(text) <= 30 ? 2 : 1;
    bal_draw_scaled_centered(c, cx, y, text, scale);
}

/* Share label such as "L58%" (buf >= 7 bytes); returns its first character. */
static const char *bal_fmt_pct(char *buf, char lead, uint32_t pct) {
    int i = 6;
    buf[i] = '\0';
    buf[--i] = '%';
    do {
        buf[--i] = (char)('0' + (pct % 10u));
        pct /= 10u;
    } while (pct > 0u && i > 1);
    buf[--i] = lead;
    return buf + i;
}

/* Unsigned subtraction is wrap-safe; reject future/unknown timestamps. */
static bool bal_press_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

/* MM:SS since the last press, with an explicit unknown state. */
static void bal_format_clock(char *buf, uint32_t age, bool valid) {
    if (!valid) {
        buf[0] = '-'; buf[1] = '-'; buf[2] = ':';
        buf[3] = '-'; buf[4] = '-'; buf[5] = '\0';
        return;
    }
    uint32_t total_seconds = age / 1000u;
    if (total_seconds > 5999u) total_seconds = 5999u;  /* 99:59 max */
    uint32_t minutes = total_seconds / 60u;
    uint32_t seconds = total_seconds % 60u;
    buf[0] = (char)('0' + (minutes / 10u) % 10u);
    buf[1] = (char)('0' + minutes % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (seconds / 10u) % 10u);
    buf[4] = (char)('0' + seconds % 10u);
    buf[5] = '\0';
}

/* Positive tilt lowers the left pan; the magnitude follows the L/R ratio. */
static int bal_beam_tilt(uint32_t left, uint32_t right) {
    uint32_t total = left + right;
    if (total == 0u || left == right) return 0;
    uint32_t difference = left > right ? left - right : right - left;
    int magnitude = (int)((difference * 24u + total / 2u) / total);
    if (magnitude == 0) magnitude = 1;       /* every imbalance is visible */
    if (magnitude > 12) magnitude = 12;
    return left > right ? magnitude : -magnitude;
}

/* Eased beam reposition: 100 ms anticipation dip against the new direction,
 * then a 300 ms ease-in-out into the new tilt. Tracks the currently displayed
 * tilt so a mid-animation retarget starts from where the beam actually is. */
static struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} bal_beam;

static int bal_beam_eased(const kso_state_t *s, int target) {
    if (bal_beam.primed == 0u || bal_beam.target != target) {
        bal_beam.from = bal_beam.primed ? bal_beam.shown : target;
        bal_beam.target = target;
        bal_beam.ms = s->now_ms;
        bal_beam.primed = 1u;
    }
    uint32_t age = s->now_ms - bal_beam.ms;
    int dir = (target > bal_beam.from) ? 1 : (target < bal_beam.from ? -1 : 0);
    int start = bal_beam.from - dir;         /* anticipation counter-move */
    int shown;
    if (age < BAL_ANTIC_MS) {
        shown = start;
    } else {
        uint32_t t = age - BAL_ANTIC_MS;
        if (t > BAL_BEAM_MS) t = BAL_BEAM_MS;
        int p = ease_in_out((int)(t * 256u / BAL_BEAM_MS));
        shown = start + (target - start) * p / 256;
    }
    bal_beam.shown = shown;
    return shown;
}

/* Follow-through clock for the L/R counters: they hold the previous value
 * until 100 ms after the beam lands, then Bayer-fade to the new value. */
static struct {
    uint32_t cur_l, cur_r;
    uint32_t prev_l, prev_r;
    uint32_t ms;
    uint8_t primed;
} bal_cnt;

static void bal_counters(const kso_state_t *s, uint32_t left, uint32_t right,
                         uint32_t *show_l, uint32_t *show_r, int *level) {
    if (bal_cnt.primed == 0u) {
        bal_cnt.cur_l = left; bal_cnt.cur_r = right;
        bal_cnt.prev_l = left; bal_cnt.prev_r = right;
        bal_cnt.ms = s->now_ms;
        bal_cnt.primed = 1u;
    } else if (bal_cnt.cur_l != left || bal_cnt.cur_r != right) {
        bal_cnt.prev_l = bal_cnt.cur_l;
        bal_cnt.prev_r = bal_cnt.cur_r;
        bal_cnt.cur_l = left;
        bal_cnt.cur_r = right;
        bal_cnt.ms = s->now_ms;
    }
    uint32_t age = s->now_ms - bal_cnt.ms;
    if (age < BAL_CNT_DELAY) {
        *show_l = bal_cnt.prev_l;
        *show_r = bal_cnt.prev_r;
        *level = 16;
    } else {
        uint32_t t = age - BAL_CNT_DELAY;
        if (t > BAL_CNT_FADE) t = BAL_CNT_FADE;
        int p = ease_out((int)(t * 256u / BAL_CNT_FADE));
        *show_l = bal_cnt.cur_l;
        *show_r = bal_cnt.cur_r;
        *level = (p * 16) / 256;
    }
}

/* Open triangular fulcrum with an inner brace and a broad foot. */
static void bal_draw_fulcrum(kso_canvas_t *c) {
    kso_vline(c, 32, BAL_PIVOT_Y + 3, 14, true);
    kso_line(c, 32, 50, 14, 94, true);
    kso_line(c, 32, 50, 50, 94, true);
    kso_hline(c, 14, 94, 37, true);
    kso_line(c, 32, 60, 24, 86, true);
    kso_line(c, 32, 60, 40, 86, true);
    kso_hline(c, 24, 86, 17, true);
    kso_hline(c, 27, 76, 11, true);
    kso_hline(c, 8, 98, 49, true);
}

/* A pan hangs from two strings; its weight and label move with the beam.
 * The slow sine bob is support-layer texture and never reverses the tilt. */
static void bal_draw_pan(kso_canvas_t *c, int cx, int beam_y,
                         const char *label, uint32_t now_ms, uint32_t phase) {
    int bob = (kso_sin32(now_ms / 200u + phase) * 2) / 127;
    int pan_y = beam_y + 22 + bob;
    kso_line(c, cx, beam_y, cx - 6, pan_y, true);
    kso_line(c, cx, beam_y, cx + 6, pan_y, true);
    kso_blit_mask(c, cx - 4, pan_y - 6, 8, 5, BAL_WEIGHT, true);
    kso_fill_round_rect(c, cx - BAL_PAN_W / 2, pan_y,
                        BAL_PAN_W, BAL_PAN_H, 2, true);
    kso_draw_text_centered(c, cx, pan_y + 1, label, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t left = bal_cap_keys(s->left_presses);
    uint32_t right = bal_cap_keys(s->right_presses);
    int target = bal_beam_tilt(left, right);
    int tilt = bal_beam_eased(s, target);

    /* Texture: a subtle sine rock rides the eased tilt but never reverses
     * the direction of the imbalance. */
    int rock = tilt;
    if (target != 0) {
        rock += (kso_sin32(s->now_ms / 200u) * 2) / 127;
        if (target > 0 && rock < 1) rock = 1;
        if (target < 0 && rock > -1) rock = -1;
        if (rock > 14) rock = 14;
        if (rock < -14) rock = -14;
    }
    int left_y = BAL_PIVOT_Y + rock;
    int right_y = BAL_PIVOT_Y - rock;

    bal_draw_fulcrum(c);
    bal_draw_pan(c, 8, left_y, "L", s->now_ms, 0u);
    bal_draw_pan(c, 56, right_y, "R", s->now_ms, 11u);

    /* The beam passes through the fixed center pivot. */
    kso_line(c, 8, left_y, 56, right_y, true);
    kso_fill_circle(c, 32, BAL_PIVOT_Y, 3, true);
    kso_px(c, 32, BAL_PIVOT_Y, false);

    kso_draw_text_centered(c, 32, 2, "BALANCE", true);
    kso_draw_text_centered(c, 32, 11, "L / R", true);

    /* Counters follow through 100 ms after the beam lands, Bayer-fading in. */
    uint32_t show_l, show_r;
    int level;
    bal_counters(s, left, right, &show_l, &show_r, &level);
    kso_draw_text_centered(c, 16, 102, "L", true);
    bal_draw_u32_fade_centered(c, 16, 112, show_l, level);
    kso_draw_text_centered(c, 48, 102, "R", true);
    bal_draw_u32_fade_centered(c, 48, 112, show_r, level);
    kso_draw_text_centered(c, 32, 121, "PRESSES", true);
}

/* A sine-driven tape head makes the receipt visibly alive at a low cadence.
 * Continuous loop: linear phase is per spec for ambient texture. */
static void bal_receipt_scan(kso_canvas_t *c, uint32_t now_ms) {
    int x = 2 + (kso_sin32(now_ms / 200u) + 127) * 56 / 254;
    kso_fill_rect(c, x, 11, 5, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t left = bal_cap_keys(s->left_presses);
    uint32_t right = bal_cap_keys(s->right_presses);
    uint32_t total = left + right;
    uint32_t age = 0u;
    bool have_age = bal_press_age(s, &age);
    bool active = have_age && age < BAL_ACTIVE_MS;
    char clock[6];
    char left_pct_buf[7];
    char right_pct_buf[7];
    const char *left_pct_text;
    const char *right_pct_text;
    uint32_t left_pct;
    uint32_t right_pct;
    int left_fill;

    kso_draw_text_centered(c, 32, 2, "RECEIPT", true);
    bal_receipt_scan(c, s->now_ms);
    kso_hline(c, 2, 15, 60, true);

    kso_draw_text_centered(c, 32, 19, "TOTAL", true);
    bal_draw_reading(c, 32, 28, total);
    kso_hline(c, 2, 45, 60, true);

    bal_format_clock(clock, age, have_age);
    kso_draw_text_centered(c, 32, 49, active ? "ACTIVE" : "IDLE", true);
    kso_draw_text_centered(c, 32, 59, clock, true);
    kso_hline(c, 2, 68, 60, true);

    kso_draw_text_centered(c, 32, 71, "WPM", true);
    bal_draw_reading(c, 32, 80, (uint32_t)s->wpm);

    /* Zero presses is a neutral 50/50 receipt rather than a divide-by-zero. */
    left_pct = total > 0u ? (left * 100u + total / 2u) / total : 50u;
    right_pct = 100u - left_pct;
    left_pct_text = bal_fmt_pct(left_pct_buf, 'L', left_pct);
    right_pct_text = bal_fmt_pct(right_pct_buf, 'R', right_pct);
    kso_draw_text(c, 2, 98, left_pct_text, true);
    kso_draw_text(c, 62 - kso_text_width(right_pct_text), 98,
                  right_pct_text, true);

    /* Solid left share, Bayer-dithered right share (density follows the
     * right percentage — texture layer), and a clear split edge. */
    kso_rect(c, BAL_BAR_X, BAL_BAR_Y, BAL_BAR_W, 8, true);
    left_fill = total > 0u
        ? (int)((left * (uint32_t)BAL_BAR_INNER + total / 2u) / total)
        : BAL_BAR_INNER / 2;
    if (left > 0u && left_fill == 0) left_fill = 1;
    if (right > 0u && left_fill >= BAL_BAR_INNER) left_fill = BAL_BAR_INNER - 1;
    if (left_fill > 0) {
        kso_fill_rect(c, BAL_BAR_X + 1, BAL_BAR_Y + 1, left_fill, 6, true);
    }
    int right_level = (int)(right_pct * 16u / 100u);
    for (int x = BAL_BAR_X + 1 + left_fill;
         x < BAL_BAR_X + 1 + BAL_BAR_INNER; x++) {
        for (int y = BAL_BAR_Y + 1; y < BAL_BAR_Y + 7; y++) {
            if (fade_hit(x, y, right_level)) kso_px(c, x, y, true);
        }
    }
    if (left_fill > 0 && left_fill < BAL_BAR_INNER) {
        kso_vline(c, BAL_BAR_X + 1 + left_fill, BAL_BAR_Y, 8, true);
    }

    kso_draw_text_centered(c, 32, 120, "L / R", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
