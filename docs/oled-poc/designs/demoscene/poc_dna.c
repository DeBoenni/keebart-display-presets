// Animation: balanced
/*
 * PoC 8 — "DNA Helix" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttled when idle. A stateless
 * phase clock turns faster with WPM and winds down to a near-stop after
 * ten seconds without a keypress. Each press also launches three thick
 * transcription rungs which travel up the left-hand helix.
 *
 * Left:  full-height rotating double helix, alternating solid/dotted
 *        base-pair rungs, transcription pulses, and a layer pill.
 * Right: end-on view down the helix axis — two orbiting strand dots and
 *        sweeping projected rungs like a propeller, plus a WPM readout.
 */
#include "oled_canvas.h"

#define DNA_CENTER_X 32
#define DNA_AMPLITUDE 20
#define DNA_Y_PHASE 1u
#define DNA_IDLE_MS 10000u
#define DNA_IDLE_DIV 16u
#define DNA_PULSE_MS 1800u
#define DNA_PULSE_TRAVEL 140u
#define DNA_NO_PRESS 0xFFFFFFFFu

/* Return the age of the latest press, or DNA_NO_PRESS if there is none. */
static uint32_t dna_press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) {
        return DNA_NO_PRESS;
    }
    return s->now_ms - s->last_press_ms;
}

/*
 * A continuous clock for the rotation phase. During the active window it
 * follows now_ms; afterwards only one sixteenth of elapsed time is added.
 * Thus idle motion slows without a phase jump at the ten-second boundary.
 */
static uint32_t dna_clock(const kso_state_t *s) {
    uint32_t age = dna_press_age(s);
    if (age == DNA_NO_PRESS) return s->now_ms / DNA_IDLE_DIV;
    if (age <= DNA_IDLE_MS) return s->now_ms;
    return s->last_press_ms + DNA_IDLE_MS + (age - DNA_IDLE_MS) / DNA_IDLE_DIV;
}

/* One 32-step sine phase per 60..180 ms, selected by WPM. */
static uint32_t dna_phase(const kso_state_t *s) {
    uint32_t wpm = s->wpm;
    if (wpm > 120u) wpm = 120u;
    return dna_clock(s) / (180u - wpm);
}

/* Strand zero uses phase; strand one is exactly anti-phase (+16 steps). */
static int dna_strand_x(uint32_t phase, int y, uint32_t strand_offset) {
    uint32_t p = phase + (uint32_t)y * DNA_Y_PHASE + strand_offset;
    return DNA_CENTER_X + (kso_sin32(p) * DNA_AMPLITUDE) / 127;
}

/* Solid lines use the SDK Bresenham primitive; dotted lines keep every other step. */
static void dna_draw_line(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                          bool dotted, uint32_t salt) {
    if (!dotted) {
        kso_line(c, x0, y0, x1, y1, true);
        return;
    }

    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int steps = dx > dy ? dx : dy;
    if (steps == 0) {
        kso_px(c, x0, y0, true);
        return;
    }

    uint32_t parity = (salt >> 24) & 1u;
    for (int i = 0; i <= steps; i++) {
        if ((((unsigned)i + parity) & 1u) == 0u) {
            int x = x0 + (x1 - x0) * i / steps;
            int y = y0 + (y1 - y0) * i / steps;
            kso_px(c, x, y, true);
        }
    }
}

/* Draw one base-pair rung, optionally two pixels thick for a pulse. */
static void dna_rung(kso_canvas_t *c, int y, uint32_t phase,
                     bool dotted, bool thick) {
    int xa = dna_strand_x(phase, y, 0u);
    int xb = dna_strand_x(phase, y, 16u);
    uint32_t hash = (uint32_t)(y / 8) * 2654435761u + 97u;
    dna_draw_line(c, xa, y, xb, y, dotted, hash);
    if (thick) dna_draw_line(c, xa, y + 1, xb, y + 1, dotted, hash);
}

/* Plot every two pixels and join consecutive samples on both strands. */
static void dna_helix(kso_canvas_t *c, uint32_t phase) {
    for (int y = 0; y < (int)KSO_HEIGHT; y += 2) {
        int next_y = y + 2;
        int xa = dna_strand_x(phase, y, 0u);
        int xb = dna_strand_x(phase, y, 16u);
        int next_xa = dna_strand_x(phase, next_y, 0u);
        int next_xb = dna_strand_x(phase, next_y, 16u);
        kso_px(c, xa, y, true);
        kso_px(c, xb, y, true);
        kso_line(c, xa, y, next_xa, next_y, true);
        kso_line(c, xb, y, next_xb, next_y, true);
    }

    for (int y = 0; y < (int)KSO_HEIGHT; y += 8) {
        dna_rung(c, y, phase, ((y / 8) & 1) != 0, false);
    }
}

/* Three double-thick rungs rise from the bottom after the latest press. */
static void dna_transcription_pulse(kso_canvas_t *c, const kso_state_t *s,
                                    uint32_t phase) {
    uint32_t age = dna_press_age(s);
    if (age >= DNA_PULSE_MS) return;

    int rise = (int)(age * DNA_PULSE_TRAVEL / DNA_PULSE_MS);
    for (int i = 0; i < 3; i++) {
        int y = (int)KSO_HEIGHT - 1 - rise - i * 12;
        if (y < 0 || y >= (int)KSO_HEIGHT) continue;
        dna_rung(c, y, phase, false, true);
    }
}

static void dna_layer_pill(kso_canvas_t *c, const kso_state_t *s) {
    char name[11];
    const char *source = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    while (i < 10 && source[i] != '\0') {
        name[i] = source[i];
        i++;
    }
    name[i] = '\0';
    kso_fill_round_rect(c, 2, 2, 60, 14, 4, true);
    kso_draw_text_centered(c, DNA_CENTER_X, 6, name, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = dna_phase(s);
    dna_helix(c, phase);
    dna_transcription_pulse(c, s, phase);
    dna_layer_pill(c, s);
}

/* End-on projection: sine for x and a quarter-turn-shifted sine for y. */
static int dna_orbit_x(int cx, uint32_t phase, int radius) {
    return cx + (kso_sin32(phase) * radius) / 127;
}

static int dna_orbit_y(int cy, uint32_t phase, int radius) {
    return cy + (kso_sin32(phase + 8u) * radius) / 127;
}

static void dna_end_on(kso_canvas_t *c, uint32_t phase) {
    const int cx = DNA_CENTER_X;
    const int cy = 58;
    const int radius = 23;

    /* A dotted orbit makes the axial viewing direction explicit. */
    for (uint32_t p = 0u; p < 32u; p += 2u) {
        kso_px(c, dna_orbit_x(cx, p, radius), dna_orbit_y(cy, p, radius), true);
    }

    /* Several projected base pairs form a rotating propeller. */
    for (uint32_t i = 0u; i < 3u; i++) {
        uint32_t p = phase + i * 5u;
        int x0 = dna_orbit_x(cx, p, radius);
        int y0 = dna_orbit_y(cy, p, radius);
        int x1 = dna_orbit_x(cx, p + 16u, radius);
        int y1 = dna_orbit_y(cy, p + 16u, radius);
        uint32_t hash = i * 2654435761u + 97u;
        dna_draw_line(c, x0, y0, x1, y1, i != 0u, hash);
    }

    /* The two actual strand ends are larger than the projected rungs. */
    int x0 = dna_orbit_x(cx, phase, radius);
    int y0 = dna_orbit_y(cy, phase, radius);
    int x1 = dna_orbit_x(cx, phase + 16u, radius);
    int y1 = dna_orbit_y(cy, phase + 16u, radius);
    kso_fill_circle(c, x0, y0, 2, true);
    kso_fill_circle(c, x1, y1, 2, true);
    kso_fill_circle(c, cx, cy, 2, true);
}

static void dna_draw_wpm(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char digits[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, digits, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = dna_phase(s);
    kso_draw_text_centered(c, DNA_CENTER_X, 4, "END-ON", true);
    kso_draw_text_centered(c, DNA_CENTER_X, 14, "HELIX AXIS", true);
    dna_end_on(c, phase);

    if (dna_press_age(s) < DNA_PULSE_MS) {
        kso_draw_text_centered(c, DNA_CENTER_X, 96, "TX PULSE", true);
    } else {
        kso_draw_text_centered(c, DNA_CENTER_X, 96, "BASE PAIRS", true);
    }

    kso_hline(c, 4, 110, 56, true);
    kso_draw_text(c, 2, 118, "WPM", true);
    dna_draw_wpm(c, 32, 118, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
