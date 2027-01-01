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
 *
 * Motion: the sine swing already gives every bob a natural arc (no
 *   straight-line motion). HERO = the bob wave (left: bobs; right: the
 *   polyline). SUPPORT = the staggered press kick and its Bayer halo.
 *   TEXTURE = slow dithered dust drifting behind the strings.
 *   Anticipation: in the 100 ms before bob i receives its kick it
 *   counter-swings (negative amplitude) — a visible wind-up. Stagger: bob i
 *   is kicked i*100 ms after the press (capped at 500 ms), so the hit
 *   ripples down the line instead of striking all ten at once.
 *   Follow-through: the kick decays on an ease-out curve over 1600 ms (fast
 *   hit, gentle settle) and the halo fades by Bayer density over 200 ms.
 *   All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* ---------- motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------- */

/* t in [0,256] -> [0,256]. Quarter-sine decelerate, linearly interpolated
 * between kso_sin32 table entries for full 256-step resolution. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 32u;
    uint32_t frac = (uint32_t)t % 32u;
    int a = kso_sin32(ph);
    int b = kso_sin32(ph + 1u);
    int s = a + ((b - a) * (int)frac) / 32;
    return (s * 256) / 127;
}

/* 4x4 Bayer ordered dither: simulates opacity levels 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return (int)BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < level;
}

#define PW_COUNT 10u
#define PW_SYNC_MS 30000u
#define PW_KICK_MS 1600u
#define PW_KICK_MAX 8
#define PW_PIVOT_Y 14

/* Cycle-local time gives every pendulum a common re-sync boundary. */
static uint32_t pw_cycle_ms(const kso_state_t *s) {
    return s->now_ms % PW_SYNC_MS;
}

/* Press kick for bob i: staggered i*100 ms after the press (capped at
 * 500 ms), a 100 ms anticipation counter-swing just before the hit, and an
 * ease-out decay over PW_KICK_MS (fast hit, gentle settle). Returns a value
 * in -2..PW_KICK_MAX. */
static int pw_kick(const kso_state_t *s, unsigned i) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0;
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t delay = (uint32_t)i * 100u;
    if (delay > 500u) delay = 500u;
    if (age < delay) {
        /* anticipation window: counter-swing before this bob is hit */
        return age + 100u >= delay ? -2 : 0;
    }
    uint32_t a = age - delay;
    if (a >= PW_KICK_MS) return 0;
    int remaining = 256 - ease_out((int)(a * 256u / PW_KICK_MS));
    return remaining * PW_KICK_MAX / 256;
}

/* ms since bob i's kick landed; 0xFFFFFFFF when it is not in its 200 ms
 * halo window (used by the support-layer sparkle). */
static uint32_t pw_kick_age(const kso_state_t *s, unsigned i) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 0xFFFFFFFFu;
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t delay = (uint32_t)i * 100u;
    if (delay > 500u) delay = 500u;
    if (age < delay) return 0xFFFFFFFFu;
    uint32_t a = age - delay;
    return a < 200u ? a : 0xFFFFFFFFu;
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

static int pw_left_amplitude(const kso_state_t *s, unsigned i) {
    int amplitude = 4 + (int)s->wpm / 64;
    amplitude += pw_kick(s, i) / 2;
    if (amplitude > 8) amplitude = 8;
    if (amplitude < 1) amplitude = 1;
    return amplitude;
}

static int pw_right_amplitude(const kso_state_t *s, unsigned i) {
    int amplitude = 18 + (int)s->wpm / 16;
    amplitude += pw_kick(s, i);
    if (amplitude > 28) amplitude = 28;
    if (amplitude < 4) amplitude = 4;
    return amplitude;
}

static int pw_left_x(const kso_state_t *s, unsigned i) {
    return pw_pivot_x(i) + pw_angle(s, i) * pw_left_amplitude(s, i) / 127;
}

static int pw_left_y(const kso_state_t *s, unsigned i) {
    int angle = pw_angle(s, i);
    int length = 80 + (int)i * 3;
    /* Small-angle vertical rise keeps the strings physical at the extremes. */
    int rise = (angle * angle / 127) / 8;
    return PW_PIVOT_Y + length - rise;
}

static int pw_right_x(const kso_state_t *s, unsigned i) {
    return 32 + pw_angle(s, i) * pw_right_amplitude(s, i) / 127;
}

static int pw_right_y(unsigned i) {
    return 22 + (int)i * 9;
}

/* SUPPORT layer: a Bayer-dithered halo marks the bob currently receiving its
 * staggered kick, fading over 200 ms (density fade, not binary on/off). */
static void pw_halo(kso_canvas_t *c, const kso_state_t *s, unsigned i, int x, int y) {
    uint32_t a = pw_kick_age(s, i);
    if (a == 0xFFFFFFFFu) return;
    int level = 16 - (int)(a * 16u / 200u);
    if (dither_on(x - 3, y - 3, level)) kso_px(c, x - 3, y - 3, true);
    if (dither_on(x + 3, y - 3, level)) kso_px(c, x + 3, y - 3, true);
    if (dither_on(x - 3, y + 3, level)) kso_px(c, x - 3, y + 3, true);
    if (dither_on(x + 3, y + 3, level)) kso_px(c, x + 3, y + 3, true);
}

/* TEXTURE layer: slow hash-placed dust bobbing behind the strings. */
static void pw_dust(kso_canvas_t *c, const kso_state_t *s) {
    for (uint32_t i = 0u; i < 5u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = 3 + (int)((h >> 8) % 58u);
        int y = 20 + (int)((h >> 16) % 100u)
                + kso_sin32(s->now_ms / 400u + i * 5u) / 64;
        if (dither_on(x, y, 4)) kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "PENDULUM", true);
    pw_dust(c, s);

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
        pw_halo(c, s, i, bob_x, bob_y);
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
    pw_halo(c, s, 0u, previous_x, previous_y);
    for (unsigned i = 1u; i < PW_COUNT; i++) {
        int x = pw_right_x(s, i);
        int y = pw_right_y(i);
        kso_line(c, previous_x, previous_y, x, y, true);
        kso_fill_circle(c, x, y, 1, true);
        pw_halo(c, s, i, x, y);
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
