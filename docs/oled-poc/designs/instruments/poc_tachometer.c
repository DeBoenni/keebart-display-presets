// Animation: balanced
/*
 * PoC 7 — "WPM Tachometer" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. The needle holds at the reported WPM, then falls to rest over 800 ms
 * after a 1200 ms idle timeout. Session peak is the only retained state;
 * the activity trace and all gauge geometry are deterministic from state.
 *
 * Left:  0..120 WPM tick arc, 0/60/120 labels, hatched 100+ redline,
 *        needle, session-peak dot, current numeric readout, activity trace.
 * Right: large session-PEAK digits, current-WPM vertical bar, GEAR <n>
 *        with layer-name caption, and a matching activity trace.
 *
 * Motion: easing family = ease-out for the idle fall (800 ms, decelerating
 *         into rest) and the peak-dot fade-in (200 ms). HERO = dial needle;
 *         SUPPORT = session-peak dot (Bayer-dithered fade-in) and the
 *         current-WPM bar (follows the eased value); TEXTURE = activity
 *         trace (slow sine loop). Anticipation: the needle kicks 1 phase
 *         step up-scale during the first 100 ms of the idle fall before
 *         dropping. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the idle fall and the peak-dot fade-in (4x4 Bayer ordered
 * dithering). All durations are multiples of 100 ms.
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

#define TACHO_MAX_WPM  120u
#define TACHO_IDLE_MS  1200u
#define TACHO_FALL_MS  800u
#define TACHO_CX       32
#define TACHO_CY       82

static uint8_t session_peak;
static uint32_t peak_ms;   /* when the session peak was last set */

/* Decimal without leading zeroes; four bytes suffice for any uint8_t. */
static void format_u8(char *buf, uint8_t value) {
    int i = 0;
    if (value >= 100u) buf[i++] = (char)('0' + value / 100u);
    if (value >= 10u) buf[i++] = (char)('0' + (value / 10u) % 10u);
    buf[i++] = (char)('0' + value % 10u);
    buf[i] = '\0';
}

/* Hold briefly, then sweep down to zero; unsigned subtraction is wrap-safe.
 * The fall is ease-out: the needle drops quickly at first and decelerates
 * into rest instead of falling at constant speed. */
static uint8_t displayed_wpm(const kso_state_t *s) {
    uint32_t idle = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || idle >= TACHO_IDLE_MS + TACHO_FALL_MS) {
        return 0u;
    }
    if (idle <= TACHO_IDLE_MS) return s->wpm;
    int t = (int)((idle - TACHO_IDLE_MS) * 256u / TACHO_FALL_MS);
    int eased = 256 - ease_out(t);   /* 256 -> 0, fast start, gentle settle */
    return (uint8_t)((uint32_t)s->wpm * (uint32_t)eased / 256u);
}

static uint8_t clamp_wpm(uint8_t wpm) {
    return wpm > (uint8_t)TACHO_MAX_WPM ? (uint8_t)TACHO_MAX_WPM : wpm;
}

/* Map 0..120 WPM to phase 0..16: left endpoint, top, right endpoint. */
static uint32_t wpm_phase(uint8_t wpm) {
    return (uint32_t)clamp_wpm(wpm) * 16u / TACHO_MAX_WPM;
}

static void dial_point(int radius, uint32_t phase, int *x, int *y) {
    *x = TACHO_CX - (kso_sin32(phase + 8u) * radius) / 127;
    *y = TACHO_CY - (kso_sin32(phase) * radius) / 127;
}

/* Scale the crisp font without introducing floating-point math. */
static void draw_digits_scaled(kso_canvas_t *c, int x, int y,
                               const char *text, int scale) {
    for (const char *p = text; *p; p++, x += 6 * scale) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)*p - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (glyph[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * scale, y + row * scale,
                                  scale, scale, true);
                }
            }
        }
    }
}

/* A restrained travelling sine trace; amplitude follows displayed WPM. */
static void draw_activity_trace(kso_canvas_t *c, uint32_t now_ms,
                                int y, uint8_t wpm) {
    int amplitude = (int)wpm / 30;
    if (amplitude > 4) amplitude = 4;
    int previous_y = y;
    for (int i = 0; i < 20; i++) {
        int x = 2 + i * 3;
        uint32_t phase = now_ms / 90u + (uint32_t)i * 2u;
        int py = y + (kso_sin32(phase) * amplitude) / 127;
        if (i == 0) kso_px(c, x, py, true);
        else kso_line(c, x - 3, previous_y, x, py, true);
        previous_y = py;
    }
}

/* Anticipation: during the first 100 ms of the idle fall the needle kicks
 * 1 phase step up-scale (counter-move) before dropping. */
static int tacho_anticipation(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    uint32_t idle = s->now_ms - s->last_press_ms;
    if (idle > TACHO_IDLE_MS && idle <= TACHO_IDLE_MS + 100u) return 1;
    return 0;
}

static void draw_dial(kso_canvas_t *c, const kso_state_t *s,
                       uint8_t current, uint8_t peak) {
    /* Continuous outer rail. */
    for (uint32_t phase = 0u; phase < 16u; phase++) {
        int x0, y0, x1, y1;
        dial_point(25, phase, &x0, &y0);
        dial_point(25, phase + 1u, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* Ten-WPM ticks, with longer ticks at 0, 60 and 120. */
    for (int wpm = 0; wpm <= (int)TACHO_MAX_WPM; wpm += 10) {
        int x0, y0, x1, y1;
        int inner = wpm % 60 == 0 ? 18 : 21;
        uint32_t phase = wpm_phase((uint8_t)wpm);
        dial_point(inner, phase, &x0, &y0);
        dial_point(25, phase, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* Hatched redline band from the 100-WPM phase to full scale. */
    for (uint32_t phase = 13u; phase < 16u; phase++) {
        int x0, y0, x1, y1;
        dial_point(27, phase, &x0, &y0);
        dial_point(27, phase + 1u, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        dial_point(31, phase, &x0, &y0);
        dial_point(31, phase + 1u, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }
    for (uint32_t phase = 13u; phase <= 16u; phase++) {
        int x0, y0, x1, y1;
        uint32_t outer_phase = phase < 16u ? phase + 1u : 16u;
        dial_point(27, phase, &x0, &y0);
        dial_point(31, outer_phase, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }

    /* Session-peak dot stays on the dial while the needle moves; it fades
     * in through Bayer dither over 200 ms when a new peak is set. */
    int peak_x, peak_y;
    dial_point(15, wpm_phase(peak), &peak_x, &peak_y);
    uint32_t pel = s->now_ms - peak_ms;
    int pop = pel < 200u ? (int)(pel * 16u / 200u) : 16;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx * dx + dy * dy <= 2 && dither_on(peak_x + dx, peak_y + dy, pop)) {
                kso_px(c, peak_x + dx, peak_y + dy, true);
            }
        }
    }

    /* Needle and short counterweight, both anchored at the dial centre. */
    uint32_t phase = wpm_phase(current) + (uint32_t)tacho_anticipation(s);
    if (phase > 16u) phase = 16u;
    int tip_x, tip_y, tail_x, tail_y;
    dial_point(22, phase, &tip_x, &tip_y);
    dial_point(4, phase + 16u, &tail_x, &tail_y);
    kso_line(c, TACHO_CX, TACHO_CY, tail_x, tail_y, true);
    kso_line(c, TACHO_CX, TACHO_CY, tip_x, tip_y, true);
    kso_fill_circle(c, TACHO_CX, TACHO_CY, 2, true);
}

static void draw_layer_caption(kso_canvas_t *c, const kso_state_t *s, int y) {
    char buf[11];
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    while (i < 10 && name[i]) {
        buf[i] = name[i];
        i++;
    }
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t current = displayed_wpm(s);
    char current_text[4];
    char peak_text[9];
    format_u8(current_text, current);

    kso_draw_text_centered(c, 32, 2, "WPM TACH", true);
    kso_draw_text_centered(c, 32, 14, "CURRENT", true);
    kso_draw_text_centered(c, 32, 25, current_text, true);

    draw_dial(c, s, current, session_peak);
    kso_draw_text_centered(c, 7, 87, "0", true);
    kso_draw_text_centered(c, 32, 46, "60", true);
    kso_draw_text_centered(c, 55, 87, "120", true);

    peak_text[0] = 'P';
    peak_text[1] = 'E';
    peak_text[2] = 'A';
    peak_text[3] = 'K';
    peak_text[4] = ' ';
    format_u8(peak_text + 5, session_peak);
    kso_draw_text_centered(c, 32, 99, peak_text, true);
    kso_draw_text_centered(c, 32, 110, "100+ ZONE", true);
    draw_activity_trace(c, s->now_ms, 122, current);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t current = displayed_wpm(s);
    uint8_t bar_wpm = clamp_wpm(current);
    char peak_text[4];
    char current_text[4];
    char gear_text[9];
    format_u8(peak_text, session_peak);
    format_u8(current_text, current);

    kso_draw_text_centered(c, 32, 2, "SESSION", true);
    int peak_width = kso_text_width(peak_text) * 3;
    draw_digits_scaled(c, 32 - peak_width / 2, 12, peak_text, 3);
    kso_draw_text_centered(c, 32, 36, "PEAK WPM", true);
    kso_hline(c, 4, 48, 56, true);

    /* Vertical current-WPM bar; the side ticks mark the 100-WPM redline. */
    kso_rect(c, 4, 56, 12, 50, true);
    int fill_h = (int)((uint32_t)bar_wpm * 48u / TACHO_MAX_WPM);
    if (bar_wpm > 0u && fill_h == 0) fill_h = 1;
    if (fill_h > 0) kso_fill_rect(c, 6, 105 - fill_h, 8, fill_h, true);
    kso_hline(c, 2, 65, 2, true);
    kso_hline(c, 16, 65, 2, true);

    kso_draw_text(c, 17, 56, "NOW", true);
    draw_digits_scaled(c, 17, 67, current_text, 2);
    kso_draw_text(c, 17, 83, "WPM", true);

    gear_text[0] = 'G';
    gear_text[1] = 'E';
    gear_text[2] = 'A';
    gear_text[3] = 'R';
    gear_text[4] = ' ';
    format_u8(gear_text + 5, s->layer);
    kso_draw_text(c, 17, 96, gear_text, true);
    draw_layer_caption(c, s, 109);
    draw_activity_trace(c, s->now_ms, 122, current);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    if (s->wpm > session_peak) {
        session_peak = s->wpm;
        peak_ms = s->now_ms;
    }
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
