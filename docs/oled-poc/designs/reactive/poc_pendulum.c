// Animation: always
/*
 * PoC 7 — "Pendulum Wave" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps while awake. Ten detuned pendulums are
 * deterministic from now_ms: at zero WPM their phase is
 * sin32(t / (40 + i * 3) + i * 5), where t is local to a 30 s sync cycle.
 * Higher WPM widens the detune, and a recent keypress adds a decaying
 * amplitude kick. The cycle-local clock makes the pattern re-sync every
 * 30 s without storing any previous frame.
 *
 * Left:  a pivot bar, ten strings and radius-2 bobs using the full height.
 * Right: the same bob displacements connected as a polyline down the
 *        screen, with a sync progress bar and re-sync counter.
 */
#include "oled_canvas.h"

#define PW_COUNT 10u
#define PW_SYNC_MS 30000u
#define PW_KICK_MS 1600u
#define PW_KICK_MAX 8u
#define PW_PIVOT_Y 14

/* Cycle-local time gives every pendulum a common re-sync boundary. */
static uint32_t pw_cycle_ms(const kso_state_t *s) {
    return s->now_ms % PW_SYNC_MS;
}

/* Unsigned subtraction keeps the press age wrap-safe. */
static int pw_kick(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || age >= PW_KICK_MS) {
        return 0;
    }
    return (int)((PW_KICK_MS - age) * PW_KICK_MAX / PW_KICK_MS);
}

/* WPM increases the per-pendulum detune while retaining the base formula. */
static int pw_angle(const kso_state_t *s, unsigned i) {
    uint32_t detune = 3u + (uint32_t)s->wpm / 32u;
    uint32_t divisor = 40u + (uint32_t)i * detune;
    uint32_t phase = pw_cycle_ms(s) / divisor + (uint32_t)i * 5u;
    return kso_sin32(phase);
}

static int pw_pivot_x(unsigned i) {
    return 8 + (int)i * 5;
}

static int pw_left_amplitude(const kso_state_t *s) {
    int amplitude = 4 + (int)s->wpm / 64;
    amplitude += pw_kick(s) / 2;
    if (amplitude > 8) amplitude = 8;
    return amplitude;
}

static int pw_right_amplitude(const kso_state_t *s) {
    int amplitude = 18 + (int)s->wpm / 16;
    amplitude += pw_kick(s);
    if (amplitude > 28) amplitude = 28;
    return amplitude;
}

static int pw_left_x(const kso_state_t *s, unsigned i) {
    return pw_pivot_x(i) + pw_angle(s, i) * pw_left_amplitude(s) / 127;
}

static int pw_left_y(const kso_state_t *s, unsigned i) {
    int angle = pw_angle(s, i);
    int length = 80 + (int)i * 3;
    /* Small-angle vertical rise keeps the strings physical at the extremes. */
    int rise = (angle * angle / 127) / 8;
    return PW_PIVOT_Y + length - rise;
}

static int pw_right_x(const kso_state_t *s, unsigned i) {
    return 32 + pw_angle(s, i) * pw_right_amplitude(s) / 127;
}

static int pw_right_y(unsigned i) {
    return 22 + (int)i * 9;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "PENDULUM", true);

    /* Two-pixel pivot bar and ten independently phased strings. */
    kso_hline(c, 3, 11, 58, true);
    kso_hline(c, 5, 12, 54, true);
    for (unsigned i = 0u; i < PW_COUNT; i++) {
        int pivot_x = pw_pivot_x(i);
        int bob_x = pw_left_x(s, i);
        int bob_y = pw_left_y(s, i);
        kso_line(c, pivot_x, PW_PIVOT_Y, bob_x, bob_y, true);
        kso_fill_circle(c, pivot_x, PW_PIVOT_Y, 1, true);
        kso_fill_circle(c, bob_x, bob_y, 2, true);
    }

    /* A floor line leaves the bobs room to travel through the full height. */
    kso_hline(c, 3, 126, 58, true);
}

static void pw_draw_sync_counter(kso_canvas_t *c, uint32_t sync) {
    char text[10] = "RESYNC 00";
    sync %= 100u;
    text[7] = (char)('0' + sync / 10u);
    text[8] = (char)('0' + sync % 10u);
    kso_draw_text_centered(c, 32, 117, text, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "WAVE VIEW", true);
    kso_rect(c, 2, 16, 60, 90, true);

    /* A dotted centre reference makes the travelling displacement readable. */
    for (int y = 20; y <= 102; y += 4) {
        kso_px(c, 32, y, true);
    }

    /* Connect the ten bob x-positions in order, snaking down the display. */
    int previous_x = pw_right_x(s, 0u);
    int previous_y = pw_right_y(0u);
    kso_fill_circle(c, previous_x, previous_y, 1, true);
    for (unsigned i = 1u; i < PW_COUNT; i++) {
        int x = pw_right_x(s, i);
        int y = pw_right_y(i);
        kso_line(c, previous_x, previous_y, x, y, true);
        kso_fill_circle(c, x, y, 1, true);
        previous_x = x;
        previous_y = y;
    }

    /* The filling bar and counter make the 30 s re-sync explicit. */
    uint32_t cycle_ms = pw_cycle_ms(s);
    kso_rect(c, 4, 109, 56, 5, true);
    kso_fill_rect(c, 5, 110, (int)(54u * cycle_ms / PW_SYNC_MS), 3, true);
    pw_draw_sync_counter(c, s->now_ms / PW_SYNC_MS);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
