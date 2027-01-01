// Animation: balanced
/*
 * PoC 930 — "Cadence Gate" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. A marker falls toward the hit line once per WPM-derived gate. Press
 * phase is measured against the nearest gate: negative is early, positive
 * late, and a small window around zero is on time. Five event slots retain
 * the notches needed for a real consecutive-hit streak; all drawing motion
 * is otherwise a pure function of the state snapshot and now_ms.
 *
 * Left:  four hash-seeded note lanes, a descending horizontal sweep, a
 *        bottom hit line, newest-press flash, and a five-notch timing rail.
 * Right: circular timing dial with a tempo arc and early/late error needle,
 *        five streak pips, last_key hit token, WPM, and a cadence trace.
 *
 * Motion: easing family = ease-in (gravity) for the falling marker and notes,
 *         ease-out for the hit flash and streak-pip settles. HERO = marker
 *         sweep + hit flash; SUPPORT = error needle and streak pips
 *         (staggered 100 ms per pip, capped at 500 ms); TEXTURE = cadence
 *         trace and orbiting tempo arc (continuous loops, intentionally
 *         linear). Anticipation: gate brackets pull in 1 px during the
 *         100 ms before impact. Follow-through: the flash fades through 4x4
 *         Bayer dither over 500 ms and the pips settle after it. All
 *         durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-in (accelerating fall, like gravity) drives the marker and notes;
 * ease-out drives the hit flash and streak-pip settles. Fades use 4x4 Bayer
 * ordered dithering. All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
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

#define CADENCE_HISTORY 5u
#define CADENCE_NOTES_PER_LANE 3
#define CADENCE_RUNWAY_TOP 30
#define CADENCE_HIT_Y 103
#define CADENCE_NOTCH_Y 114
#define CADENCE_DIAL_CX 32
#define CADENCE_DIAL_CY 46
#define CADENCE_DIAL_R 20
#define CADENCE_FLASH_MS 500u
#define CADENCE_NOTCH_LIFE_MS 3600u
#define CADENCE_STREAK_GAP_MS 2500u
#define CADENCE_NO_AGE 0xFFFFFFFFu

typedef struct {
    int16_t error_ms[CADENCE_HISTORY];
    uint16_t period_ms[CADENCE_HISTORY];
    uint32_t at_ms[CADENCE_HISTORY];
    bool is_close[CADENCE_HISTORY];
    uint32_t seen_left;
    uint32_t seen_right;
    uint32_t seen_press_ms;
    uint8_t head;
    uint8_t count;
    uint8_t streak;
    bool primed;
} cadence_history_t;

/* Only timing history is retained; the note field and all sweep geometry are
 * recalculated from the input snapshot on every render. */
static cadence_history_t g_cadence;

static uint32_t cadence_hash8(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static uint32_t cadence_key_hash(const char *key) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < 32 && key[i] != '\0'; i++) {
        h ^= (uint32_t)(unsigned char)key[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t cadence_total(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    return total < s->left_presses ? 0xFFFFFFFFu : total;
}

/* Five keys per word: 60000 / (5 * WPM), with readable extreme-WPM limits. */
static uint32_t cadence_period(uint8_t wpm) {
    uint32_t period = wpm == 0u ? 600u : 12000u / (uint32_t)wpm;
    if (period < 120u) period = 120u;
    if (period > 1200u) period = 1200u;
    return period;
}

/* Unsigned subtraction handles a wrapping millisecond clock; a large delta
 * is treated as an unknown/future timestamp rather than a huge flash age. */
static uint32_t cadence_elapsed(uint32_t now_ms, uint32_t then_ms) {
    uint32_t age = now_ms - then_ms;
    return age < 0x80000000u ? age : CADENCE_NO_AGE;
}

static uint32_t cadence_press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return CADENCE_NO_AGE;
    return cadence_elapsed(s->now_ms, s->last_press_ms);
}

/* Signed distance to the closest gate boundary, in milliseconds. */
static int cadence_error_at(uint32_t at_ms, uint32_t period) {
    uint32_t phase = at_ms % period;
    uint32_t half = period / 2u;
    if (phase > half) return -((int)(period - phase));
    return (int)phase;
}

static int cadence_abs(int value) {
    return value < 0 ? -value : value;
}

static int cadence_window(uint32_t period) {
    uint32_t window = period / 8u;
    if (window < 18u) window = 18u;
    if (window > 90u) window = 90u;
    return (int)window;
}

static bool cadence_close_hit(int error, uint32_t period) {
    return cadence_abs(error) <= cadence_window(period);
}

static void cadence_clear_history(void) {
    g_cadence.head = 0u;
    g_cadence.count = 0u;
    g_cadence.streak = 0u;
}

static uint8_t cadence_previous_slot(void) {
    return (uint8_t)((g_cadence.head + CADENCE_HISTORY - 1u) % CADENCE_HISTORY);
}

/* Record one observed press. If several counters advance between frames, the
 * ABI exposes only the newest timestamp, so just that observable event is
 * appended. */
static void cadence_push(const kso_state_t *s) {
    uint32_t period = cadence_period(s->wpm);
    int error = cadence_error_at(s->last_press_ms, period);
    bool close = cadence_close_hit(error, period);
    bool previous_close = false;

    if (g_cadence.count > 0u) {
        uint8_t previous = cadence_previous_slot();
        uint32_t gap = cadence_elapsed(s->last_press_ms, g_cadence.at_ms[previous]);
        previous_close = g_cadence.is_close[previous] &&
                         gap != CADENCE_NO_AGE && gap <= CADENCE_STREAK_GAP_MS;
    }

    uint8_t slot = g_cadence.head;
    g_cadence.error_ms[slot] = (int16_t)error;
    g_cadence.period_ms[slot] = (uint16_t)period;
    g_cadence.at_ms[slot] = s->last_press_ms;
    g_cadence.is_close[slot] = close;
    g_cadence.head = (uint8_t)((slot + 1u) % CADENCE_HISTORY);
    if (g_cadence.count < CADENCE_HISTORY) g_cadence.count++;

    if (!close) {
        g_cadence.streak = 0u;
    } else if (previous_close && g_cadence.streak > 0u) {
        if (g_cadence.streak < CADENCE_HISTORY) g_cadence.streak++;
    } else {
        g_cadence.streak = 1u;
    }
}

/* Prime from the current snapshot, then append only when press evidence
 * changes. Re-rendering the same snapshot therefore never double-counts. */
static void cadence_update(const kso_state_t *s) {
    uint32_t total = cadence_total(s);
    bool have_press = total != 0u && s->last_press_ms != 0u;

    if (!g_cadence.primed) {
        g_cadence.primed = true;
        cadence_clear_history();
        if (have_press) cadence_push(s);
    } else {
        bool reset = s->left_presses < g_cadence.seen_left ||
                     s->right_presses < g_cadence.seen_right ||
                     (total == 0u &&
                      (g_cadence.seen_left != 0u || g_cadence.seen_right != 0u));
        bool changed = s->left_presses != g_cadence.seen_left ||
                       s->right_presses != g_cadence.seen_right ||
                       s->last_press_ms != g_cadence.seen_press_ms;

        if (reset) {
            cadence_clear_history();
            if (have_press) cadence_push(s);
        } else if (changed) {
            if (have_press) cadence_push(s);
            else cadence_clear_history();
        }
    }

    g_cadence.seen_left = s->left_presses;
    g_cadence.seen_right = s->right_presses;
    g_cadence.seen_press_ms = s->last_press_ms;
}

static void cadence_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static uint8_t cadence_visible_streak(const kso_state_t *s) {
    uint32_t age = cadence_press_age(s);
    if (age == CADENCE_NO_AGE || age > CADENCE_STREAK_GAP_MS) return 0u;
    return g_cadence.streak;
}

static bool cadence_latest_error(const kso_state_t *s, int *error,
                                 uint32_t *period, bool *is_close) {
    uint32_t age = cadence_press_age(s);
    if (age == CADENCE_NO_AGE || age > CADENCE_NOTCH_LIFE_MS ||
        g_cadence.count == 0u) return false;

    uint8_t latest = cadence_previous_slot();
    if (g_cadence.at_ms[latest] != s->last_press_ms) return false;
    *error = g_cadence.error_ms[latest];
    *period = g_cadence.period_ms[latest];
    *is_close = g_cadence.is_close[latest];
    return true;
}

static void cadence_dial_point(int radius, uint32_t phase, int *x, int *y) {
    *x = CADENCE_DIAL_CX + (kso_sin32(phase) * radius) / 127;
    *y = CADENCE_DIAL_CY - (kso_sin32(phase + 8u) * radius) / 127;
}

/* Zero error points up; negative error bends left (early), positive right. */
static uint32_t cadence_needle_phase(int error, uint32_t period) {
    int half = (int)(period / 2u);
    int phase = half > 0 ? (error * 8) / half : 0;
    if (phase > 8) phase = 8;
    if (phase < -8) phase = -8;
    if (phase < 0) phase += 32;
    return (uint32_t)phase;
}

static void cadence_draw_dial(kso_canvas_t *c, const kso_state_t *s,
                              uint32_t period, uint32_t error_period,
                              int error, bool have_error) {
    int x0;
    int y0;
    int x1;
    int y1;

    /* Base circle and four cardinal ticks, all from the integer sine table. */
    for (uint32_t i = 0u; i < 32u; i++) {
        cadence_dial_point(CADENCE_DIAL_R, i, &x0, &y0);
        cadence_dial_point(CADENCE_DIAL_R, i + 1u, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }
    for (uint32_t i = 0u; i < 4u; i++) {
        uint32_t phase = i * 8u;
        cadence_dial_point(CADENCE_DIAL_R - 4, phase, &x0, &y0);
        cadence_dial_point(CADENCE_DIAL_R, phase, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* A short orbiting arc is the dial's live tempo indicator. */
    uint32_t scan = ((s->now_ms % period) * 32u) / period;
    for (uint32_t i = 0u; i < 5u; i++) {
        cadence_dial_point(CADENCE_DIAL_R + 3, scan + i, &x0, &y0);
        cadence_dial_point(CADENCE_DIAL_R + 3, scan + i + 1u, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* The separate error needle holds the latest press's timing offset. */
    uint32_t needle = cadence_needle_phase(have_error ? error : 0, error_period);
    cadence_dial_point(CADENCE_DIAL_R - 5, needle, &x1, &y1);
    cadence_dial_point(4, needle + 16u, &x0, &y0);
    kso_line(c, CADENCE_DIAL_CX, CADENCE_DIAL_CY, x0, y0, true);
    kso_line(c, CADENCE_DIAL_CX, CADENCE_DIAL_CY, x1, y1, true);
    kso_fill_circle(c, CADENCE_DIAL_CX, CADENCE_DIAL_CY, 2, true);
}

static void cadence_draw_trace(kso_canvas_t *c, uint32_t now_ms) {
    int previous_y = 125;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = 125 + (kso_sin32(now_ms / 75u + (uint32_t)x * 2u) * 2) / 127;
        if (x == 0) kso_px(c, x, y, true);
        else kso_line(c, x - 1, previous_y, x, y, true);
        previous_y = y;
    }
}

static void cadence_draw_runway(kso_canvas_t *c) {
    kso_vline(c, 3, CADENCE_RUNWAY_TOP, CADENCE_HIT_Y - CADENCE_RUNWAY_TOP + 1, true);
    kso_vline(c, 60, CADENCE_RUNWAY_TOP, CADENCE_HIT_Y - CADENCE_RUNWAY_TOP + 1, true);

    /* Dotted separators keep the four lanes readable beneath the notes. */
    for (int lane = 1; lane < 4; lane++) {
        int x = 3 + lane * 14;
        for (int y = CADENCE_RUNWAY_TOP; y <= CADENCE_HIT_Y; y += 4) {
            kso_px(c, x, y, true);
        }
    }
    for (int lane = 0; lane < 4; lane++) {
        char label[2];
        label[0] = (char)('1' + lane);
        label[1] = '\0';
        kso_draw_text_centered(c, 10 + lane * 14, 20, label, true);
    }

    /* Bottom hit line and its gate brackets. */
    kso_hline(c, 2, CADENCE_HIT_Y, 60, true);
    kso_vline(c, 2, CADENCE_HIT_Y - 4, 9, true);
    kso_vline(c, 61, CADENCE_HIT_Y - 4, 9, true);
    for (int lane = 0; lane <= 4; lane++) {
        kso_vline(c, 3 + lane * 14, CADENCE_HIT_Y - 3, 7, true);
    }
}

static void cadence_draw_notes(kso_canvas_t *c, const kso_state_t *s,
                               uint32_t period, uint32_t phase) {
    uint32_t pattern = cadence_total(s) / 4u;
    for (int lane = 0; lane < 4; lane++) {
        int center = 10 + lane * 14;
        for (int slot = 0; slot < CADENCE_NOTES_PER_LANE; slot++) {
            uint32_t seed = (uint32_t)lane * 73u + (uint32_t)slot * 151u + pattern * 19u;
            uint32_t h = cadence_hash8(seed);
            uint32_t offset = (h * period) >> 8;
            uint32_t note_phase = (phase + offset) % period;
            /* Ease-in fall: notes accelerate into the hit line like gravity
             * instead of descending at constant speed. */
            int fall = ease_in((int)(note_phase * 256u / period));
            int y = CADENCE_RUNWAY_TOP +
                    (CADENCE_HIT_Y - CADENCE_RUNWAY_TOP - 4) * fall / 256;
            int x = center - 4 + (int)(cadence_hash8(seed + 101u) % 5u);
            kso_fill_rect(c, x, y, 7, 3, true);
            kso_px(c, x + 3, y + 3, true);
        }
    }
}

static void cadence_draw_marker(kso_canvas_t *c, uint32_t period, uint32_t phase) {
    /* Ease-in fall: the marker accelerates into the hit line. */
    int fall = ease_in((int)(phase * 256u / period));
    int y = CADENCE_RUNWAY_TOP +
            (CADENCE_HIT_Y - CADENCE_RUNWAY_TOP) * fall / 256;
    kso_hline(c, 5, y, 54, true);
    kso_px(c, 3, y, true);
    kso_px(c, 60, y, true);
    kso_px(c, 62, y - 1, true);
    kso_px(c, 62, y + 1, true);
    /* Anticipation: in the 100 ms before impact the gate brackets pull in
     * 1 px, a counter-move that telegraphs the hit. */
    if (phase + 100u > period) {
        kso_px(c, 4, CADENCE_HIT_Y - 1, true);
        kso_px(c, 59, CADENCE_HIT_Y - 1, true);
    }
}

static void cadence_draw_flash(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = cadence_press_age(s);
    if (age == CADENCE_NO_AGE || age >= CADENCE_FLASH_MS) return;

    int lane = (int)((cadence_key_hash(s->last_key) ^ cadence_total(s)) & 3u);
    int cx = 10 + lane * 14;
    /* Follow-through: solid frame with a Bayer-dithered core whose density
     * falls over 500 ms, so the flash melts away instead of snapping off. */
    int opacity = (int)((CADENCE_FLASH_MS - age) * 16u / CADENCE_FLASH_MS);
    kso_round_rect(c, cx - 6, CADENCE_HIT_Y - 5, 13, 11, 2, true);
    for (int j = -3; j <= 3; j++) {
        for (int i = -4; i <= 4; i++) {
            if (dither_on(cx + i, CADENCE_HIT_Y + j, opacity)) {
                kso_px(c, cx + i, CADENCE_HIT_Y + j, true);
            }
        }
    }

    /* Side sparks settle 100 ms before the core has fully faded. */
    if (age + 100u < CADENCE_FLASH_MS) {
        int spark = (kso_sin32(s->now_ms / 40u) * 3) / 127;
        kso_line(c, cx - 9, CADENCE_HIT_Y + spark, cx - 7, CADENCE_HIT_Y + spark, true);
        kso_line(c, cx + 7, CADENCE_HIT_Y - spark, cx + 9, CADENCE_HIT_Y - spark, true);
    }
}

/* Newest notch occupies the rightmost slot; early caps sit above the rail,
 * late caps below it, and close hits are solid centered blocks. */
static void cadence_draw_notches(kso_canvas_t *c, const kso_state_t *s) {
    for (int x = 4; x < 60; x += 3) kso_px(c, x, CADENCE_NOTCH_Y, true);

    for (int age = 0; age < (int)g_cadence.count; age++) {
        int index = ((int)g_cadence.head + (int)CADENCE_HISTORY - 1 - age) %
                    (int)CADENCE_HISTORY;
        uint32_t event_age = cadence_elapsed(s->now_ms, g_cadence.at_ms[index]);
        if (event_age == CADENCE_NO_AGE || event_age > CADENCE_NOTCH_LIFE_MS) continue;

        int x = 4 + (4 - age) * 12;
        int error = g_cadence.error_ms[index];
        if (g_cadence.is_close[index]) {
            kso_fill_rect(c, x + 1, CADENCE_NOTCH_Y - 2, 3, 5, true);
            kso_px(c, x, CADENCE_NOTCH_Y, true);
            kso_px(c, x + 4, CADENCE_NOTCH_Y, true);
        } else if (error < 0) {
            kso_hline(c, x, CADENCE_NOTCH_Y - 5, 5, true);
            kso_vline(c, x + 2, CADENCE_NOTCH_Y - 5, 4, true);
            kso_px(c, x + 1, CADENCE_NOTCH_Y - 2, true);
            kso_px(c, x + 3, CADENCE_NOTCH_Y - 2, true);
        } else {
            kso_hline(c, x, CADENCE_NOTCH_Y + 5, 5, true);
            kso_vline(c, x + 2, CADENCE_NOTCH_Y + 2, 4, true);
            kso_px(c, x + 1, CADENCE_NOTCH_Y + 2, true);
            kso_px(c, x + 3, CADENCE_NOTCH_Y + 2, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = cadence_period(s->wpm);
    uint32_t phase = s->now_ms % period;

    kso_draw_text_centered(c, 32, 2, "CADENCE", true);
    kso_draw_text(c, 2, 11, "WPM", true);
    cadence_draw_u32(c, 24, 11, s->wpm);
    kso_draw_text(c, 46, 11, "4X", true);

    cadence_draw_runway(c);
    cadence_draw_notes(c, s, period, phase);
    cadence_draw_marker(c, period, phase);
    cadence_draw_flash(c, s);
    cadence_draw_notches(c, s);
    kso_draw_text_centered(c, 32, 121, "E  0  L", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t period = cadence_period(s->wpm);
    uint32_t error_period = period;
    int error = 0;
    bool is_close = false;
    bool have_error = cadence_latest_error(s, &error, &error_period, &is_close);

    kso_draw_text_centered(c, 32, 2, "TIMING", true);
    kso_draw_text(c, 2, 11, "WPM", true);
    cadence_draw_u32(c, 24, 11, s->wpm);

    cadence_draw_dial(c, s, period, error_period, error, have_error);
    kso_draw_text(c, 2, 43, "E", true);
    kso_draw_text(c, 57, 43, "L", true);

    const char *label = "READY";
    if (have_error) {
        if (is_close) label = "ON TIME";
        else label = error < 0 ? "EARLY" : "LATE";
    }
    kso_draw_text_centered(c, 32, 73, label, true);

    kso_draw_text_centered(c, 32, 84, "STREAK", true);
    uint8_t streak = cadence_visible_streak(s);
    uint32_t page = cadence_press_age(s);
    for (int i = 0; i < 5; i++) {
        int x = 6 + i * 11;
        kso_rect(c, x, 94, 8, 6, true);
        /* Stagger + follow-through: each pip settles 100 ms after the
         * previous one, rippling out behind the hit flash (cap 500 ms). */
        if (i < (int)streak && page != CADENCE_NO_AGE &&
            page >= (uint32_t)(i + 1) * 100u) {
            int grow = ease_out((int)((page - (uint32_t)(i + 1) * 100u) * 256u / 200u));
            int fw = 6 * grow / 256;
            if (fw > 0) kso_fill_rect(c, x + 1 + (6 - fw) / 2, 95, fw, 4, true);
        }
    }

    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_round_rect(c, 6, 105, 52, 16, 3, true);
    kso_draw_marquee_centered(c, 8, 48, 110, key, s->now_ms, true);
    cadence_draw_trace(c, s->now_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    cadence_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
