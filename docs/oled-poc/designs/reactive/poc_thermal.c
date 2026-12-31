// Animation: balanced
/*
 * PoC 930 — "Thermal Plume" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. The renderer is a pure function of the state snapshot and now_ms:
 * there is no simulation history or writable static state. WPM sets the
 * reactor's baseline heat and a recent press adds a cooldown boost. Thus a
 * fast typist gets a taller, more turbulent plume, which thins as the press
 * age grows. Modifier bits select different sine bend patterns.
 *
 * Left:  a large ordered-dither plume rises from a dark-centered keycap.
 *        Its bottom is dense, its tip is sparse, and its bright edges bend
 *        with kso_sin32; deterministic pixels rise above the tip. The keycap
 *        label is a clipped/marquee view of last_key, with WPM and a small
 *        heat gauge below.
 * Right: a segmented vertical thermometer beside a circular reactor
 *        cross-section with animated internal dither. High heat fills the
 *        core and ends the thermometer in a four-point heat star. WPM,
 *        modifier flags, and a HOT/WARM/COOL status complete the telemetry.
 */
#include "oled_canvas.h"

#define THERMAL_COOL_MS 12000u
#define THERMAL_BASE_Y 95
#define THERMAL_KEY_Y 97

/* Ordered 4x4 Bayer threshold matrix; all shade is integer dither. */
static const uint8_t THERMAL_BAYER[16] = {
    0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5
};

/* Deterministic hash for particle placement and reactor dither jitter. */
static uint32_t thermal_hash(uint32_t a, uint32_t b, uint32_t c) {
    uint32_t n = a * 2654435761u + b * 40503u + c * 9747u + 97u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    n *= 3266489917u;
    n ^= n >> 16;
    return n;
}

/* Heat 0..64: WPM supplies a baseline, a recent press supplies a boost.
 * Unsigned subtraction is wrap-safe; future/unknown timestamps simply cool. */
static int thermal_heat(const kso_state_t *s) {
    uint32_t wpm = (uint32_t)s->wpm;
    if (wpm > 120u) wpm = 120u;
    uint32_t heat = 3u + wpm * 30u / 120u;
    uint32_t age = s->now_ms - s->last_press_ms;
    if (s->last_press_ms != 0u && age < THERMAL_COOL_MS) {
        heat += (THERMAL_COOL_MS - age) * 31u / THERMAL_COOL_MS;
    }
    if (heat > 64u) heat = 64u;
    return (int)heat;
}

/* Bend grows toward the tip. WPM/heat increases amplitude and spatial
 * frequency; each modifier changes the pattern rather than just the color. */
static int thermal_bend(const kso_state_t *s, int row, int height, int heat) {
    uint32_t phase = s->now_ms / 140u +
                     (uint32_t)row * (1u + (uint32_t)heat / 32u);
    int amplitude = 2 + heat / 8;
    if ((s->mods & KSO_MOD_CTRL) != 0u) phase += 5u;
    if ((s->mods & KSO_MOD_SHIFT) != 0u) phase += (uint32_t)row * 3u;
    if ((s->mods & KSO_MOD_ALT) != 0u) amplitude += 3;
    if ((s->mods & KSO_MOD_GUI) != 0u) phase += 11u;

    int bend = kso_sin32(phase) * amplitude * row / (127 * height);
    if ((s->mods & KSO_MOD_GUI) != 0u) {
        bend += kso_sin32(phase + 9u) * amplitude * row / (254 * height);
    }
    return bend;
}

/* A few hash-placed pixels rise out of the plume and disappear at end of life.
 * Their horizontal sway is sine-driven; higher heat means more, longer-lived
 * pixels, while a cool reactor leaves only an occasional sparse ember. */
static void thermal_rising_pixels(kso_canvas_t *c, const kso_state_t *s,
                                  int heat, int plume_h) {
    int count = 4 + heat / 8;
    for (int i = 0; i < count; i++) {
        uint32_t h = thermal_hash((uint32_t)i, 0x51u, 0x97u);
        int life = 10 + heat / 4 + (int)(h % 8u);
        uint32_t rise = (uint32_t)life + 8u;
        uint32_t speed = 70u + (h >> 8) % 80u;
        uint32_t progress = (s->now_ms / speed + (h >> 16)) % rise;
        if (progress >= (uint32_t)life) continue;

        int y = THERMAL_BASE_Y - plume_h - 2 - (int)progress;
        int x = 32 + (int)((h >> 4) % 25u) - 12;
        int sway = kso_sin32(s->now_ms / 170u + (uint32_t)i * 5u);
        x += sway * (1 + heat / 24) / 127;
        uint32_t threshold = 2u + (uint32_t)heat / 8u;
        if ((h & 7u) >= threshold) continue;
        if (y > 18 && y < THERMAL_BASE_Y) {
            kso_px(c, x, y, true);
            if (heat > 40 && (h & 8u) != 0u) kso_px(c, x + 1, y, true);
        }
    }
}

/* Draw from the hot base upward. The Bayer threshold falls with height,
 * while a cleared central core leaves bright, hot edges on the 1-bit display. */
static void thermal_plume(kso_canvas_t *c, const kso_state_t *s, int heat) {
    int height = 16 + heat * 50 / 64;
    for (int row = 0; row < height; row++) {
        int y = THERMAL_BASE_Y - row;
        int half = 2 + (height - row) * 11 / height;
        int cx = 32 + thermal_bend(s, row, height, heat);
        int density = 2 + heat * (height - row) * 14 / (64 * height);
        if (density > 15) density = 15;
        int core = half / 3;
        for (int x = -half; x <= half; x++) {
            int ax = x < 0 ? -x : x;
            unsigned bx = (unsigned)(cx + x) & 3u;
            unsigned by = (unsigned)y & 3u;
            int threshold = THERMAL_BAYER[by * 4u + bx];
            bool on = threshold < density;
            bool edge = ax == half;
            if (ax == half - 1 && row < height * 3 / 4 && heat > 20) {
                edge = true;
            }
            if (edge) on = true;
            if (ax <= core && row < height * 3 / 4) on = false;
            kso_px(c, cx + x, y, on);
        }
    }
    thermal_rising_pixels(c, s, heat, height);
}

/* Unsigned decimal, no padding; the small buffer stays on the stack. */
static void thermal_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u && i > 0);
    kso_draw_text(c, x, y, buf + i, true);
}

/* A bright keycap rim surrounds a dark label well. The marquee primitive
 * clips long key names to the well instead of letting them escape the cap. */
static void thermal_keycap(kso_canvas_t *c, const kso_state_t *s, int heat) {
    kso_fill_round_rect(c, 12, THERMAL_KEY_Y, 40, 20, 4, true);
    kso_fill_round_rect(c, 14, THERMAL_KEY_Y + 2, 36, 16, 3, false);
    if (heat > 40) kso_hline(c, 18, THERMAL_KEY_Y + 16, 28, true);
    const char *key = s->last_key[0] != '\0' ? s->last_key : "KEY";
    kso_draw_marquee_centered(c, 15, 34, THERMAL_KEY_Y + 6,
                              key, s->now_ms, true);
}

/* Four-point sparkle at the top of the thermometer, only at high heat. */
static void thermal_star(kso_canvas_t *c, int cx, int cy, int heat,
                         uint32_t now_ms) {
    if (heat < 44) return;
    int pulse = (kso_sin32(now_ms / 180u) + 127) / 254;
    int r = 3 + heat / 20 + pulse;
    kso_vline(c, cx, cy - r, 2 * r + 1, true);
    kso_hline(c, cx - r, cy, 2 * r + 1, true);
    int d = r / 2;
    kso_px(c, cx - d, cy - d, true);
    kso_px(c, cx + d, cy - d, true);
    kso_px(c, cx - d, cy + d, true);
    kso_px(c, cx + d, cy + d, true);
    kso_fill_circle(c, cx, cy, 1, true);
}

/* Ten separate cells make the temperature readable even at a glance. */
static void thermal_thermometer(kso_canvas_t *c, const kso_state_t *s, int heat) {
    kso_round_rect(c, 3, 27, 10, 77, 4, true);
    kso_fill_circle(c, 8, 108, 6, true);
    kso_fill_circle(c, 8, 108, 4, false);
    int lit = 1 + heat * 9 / 64;
    for (int i = 0; i < 10; i++) {
        int y = 92 - i * 7;
        kso_rect(c, 5, y, 6, 5, true);
        if (i < lit) kso_fill_rect(c, 6, y + 1, 4, 3, true);
    }
    kso_fill_circle(c, 8, 108, 1 + heat / 16, true);
    kso_vline(c, 8, 24, 4, true);
    thermal_star(c, 8, 17, heat, s->now_ms);
}

/* Ring plus a time-jittered ordered-dither interior: a reactor cross-section
 * rather than a solid disc. The center becomes solid only at high temperature. */
static void thermal_reactor(kso_canvas_t *c, const kso_state_t *s, int heat) {
    const int cx = 40;
    const int cy = 62;
    const int r = 18;
    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_circle(c, cx, cy, r - 2, false);
    for (int dy = -r + 2; dy <= r - 2; dy++) {
        for (int dx = -r + 2; dx <= r - 2; dx++) {
            if (dx * dx + dy * dy > (r - 2) * (r - 2)) continue;
            int density = 2 + heat / 8 + (dy + r) / 6;
            if (density > 15) density = 15;
            unsigned bx = (unsigned)(cx + dx) & 3u;
            unsigned by = (unsigned)(cy + dy) & 3u;
            int threshold = THERMAL_BAYER[by * 4u + bx];
            uint32_t h = thermal_hash((uint32_t)(dx + 32),
                                      (uint32_t)(dy + 32), s->now_ms / 180u);
            int jitter = (int)(h & 3u) - 1;
            kso_px(c, cx + dx, cy + dy, threshold + jitter < density);
        }
    }
    /* Cardinal ticks and a dark-centered core ring expose the section. */
    kso_hline(c, cx - 13, cy, 4, true);
    kso_hline(c, cx + 10, cy, 4, true);
    kso_vline(c, cx, cy - 13, 4, true);
    kso_vline(c, cx, cy + 10, 4, true);
    kso_fill_circle(c, cx, cy, 5, true);
    kso_fill_circle(c, cx, cy, 3, false);
    if (heat >= 44) kso_fill_circle(c, cx, cy, 2, true);
    kso_draw_text_centered(c, cx, 84, "CORE", true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int heat = thermal_heat(s);
    kso_draw_text_centered(c, 32, 2, "THERMAL", true);
    kso_draw_text_centered(c, 32, 11, "PLUME", true);
    thermal_plume(c, s, heat);
    thermal_keycap(c, s, heat);

    kso_draw_text(c, 2, 120, "WPM", true);
    thermal_draw_u32(c, 26, 120, (uint32_t)s->wpm);
    kso_rect(c, 46, 120, 16, 7, true);
    int gauge = heat * 14 / 64;
    if (gauge > 0) kso_fill_rect(c, 47, 121, gauge, 5, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int heat = thermal_heat(s);
    kso_draw_text_centered(c, 32, 2, "REACTOR", true);
    thermal_thermometer(c, s, heat);
    thermal_reactor(c, s, heat);

    kso_draw_text(c, 18, 96, "WPM", true);
    thermal_draw_u32(c, 42, 96, (uint32_t)s->wpm);
    kso_draw_text(c, 18, 108, "MOD", true);
    char mod_text[5];
    mod_text[0] = (s->mods & KSO_MOD_CTRL) != 0u ? 'C' : '-';
    mod_text[1] = (s->mods & KSO_MOD_SHIFT) != 0u ? 'S' : '-';
    mod_text[2] = (s->mods & KSO_MOD_ALT) != 0u ? 'A' : '-';
    mod_text[3] = (s->mods & KSO_MOD_GUI) != 0u ? 'G' : '-';
    mod_text[4] = '\0';
    kso_draw_text(c, 38, 108, mod_text, true);
    const char *status = heat >= 44 ? "HOT" : heat >= 20 ? "WARM" : "COOL";
    kso_draw_text_centered(c, 32, 120, status, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
