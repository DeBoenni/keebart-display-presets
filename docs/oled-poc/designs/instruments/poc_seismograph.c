// Animation: balanced
/*
 * PoC 7 — "Press Seismograph" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. A 32-event ring stores inter-press intervals. Event spacing is
 * reconstructed from last_press_ms and now_ms: fast typing makes dense tall
 * spikes, while pauses leave flat gaps. Mutable state stays under 128 bytes.
 *
 * Left:  scrolling time grid, L-up/R-down event ticks, a bright recent-event
 *        marker, a right-edge now playhead, and L/R press counters.
 * Right: latest interval in ms, 8-pip variance regularity meter, current WPM,
 *        BURST/IDLE label, and a typing-energy rhythm trace.
 */
#include "oled_canvas.h"

#define SEISMO_CAPACITY 32u
#define SEISMO_MS_PER_PX 32u
#define SEISMO_BASELINE_Y 78

#define SEISMO_SIDE_UNKNOWN 0u
#define SEISMO_SIDE_LEFT 1u
#define SEISMO_SIDE_RIGHT 2u

typedef struct {
    uint16_t intervals[SEISMO_CAPACITY];
    uint8_t sides[SEISMO_CAPACITY];
    uint32_t previous_left;
    uint32_t previous_right;
    uint32_t previous_press_ms;
    uint8_t head;
    uint8_t count;
    bool initialized;
    bool have_press;
} seismo_state_t;

static seismo_state_t g_seismo;

_Static_assert(sizeof(seismo_state_t) <= 128u, "seismograph state exceeds 128 bytes");

static void seismo_push(uint16_t interval, uint8_t side) {
    g_seismo.intervals[g_seismo.head] = interval;
    g_seismo.sides[g_seismo.head] = side;
    g_seismo.head = (uint8_t)((g_seismo.head + 1u) % SEISMO_CAPACITY);
    if (g_seismo.count < SEISMO_CAPACITY) g_seismo.count++;
}

static uint8_t seismo_event_side(const kso_state_t *s) {
    uint32_t left_delta = s->left_presses - g_seismo.previous_left;
    uint32_t right_delta = s->right_presses - g_seismo.previous_right;
    if (left_delta > right_delta) return SEISMO_SIDE_LEFT;
    if (right_delta > left_delta) return SEISMO_SIDE_RIGHT;
    return SEISMO_SIDE_UNKNOWN;
}

/* Observe at most one new press per render; intermediate timestamps are not
 * present in the ABI and therefore are not invented. */
static void seismo_update(const kso_state_t *s) {
    bool any_press = s->left_presses != 0u || s->right_presses != 0u;

    if (!g_seismo.initialized) {
        g_seismo.initialized = true;
        g_seismo.previous_left = s->left_presses;
        g_seismo.previous_right = s->right_presses;
        g_seismo.previous_press_ms = s->last_press_ms;
        if (any_press) {
            seismo_push(0u, SEISMO_SIDE_UNKNOWN);
            g_seismo.have_press = true;
        }
        return;
    }

    bool changed = s->left_presses != g_seismo.previous_left
                || s->right_presses != g_seismo.previous_right
                || s->last_press_ms != g_seismo.previous_press_ms;
    if (!changed) return;

    if (!any_press) {
        g_seismo.head = 0u;
        g_seismo.count = 0u;
        g_seismo.have_press = false;
    } else {
        uint8_t side = seismo_event_side(s);
        uint16_t interval = 0u;
        if (g_seismo.have_press) {
            uint32_t delta = s->last_press_ms - g_seismo.previous_press_ms;
            interval = delta > 65535u ? 65535u : (uint16_t)delta;
        }
        seismo_push(interval, side);
        g_seismo.have_press = true;
    }

    g_seismo.previous_left = s->left_presses;
    g_seismo.previous_right = s->right_presses;
    g_seismo.previous_press_ms = s->last_press_ms;
}

static uint16_t seismo_latest_interval(void) {
    if (g_seismo.count == 0u) return 0u;
    uint8_t latest = (uint8_t)((g_seismo.head + SEISMO_CAPACITY - 1u) % SEISMO_CAPACITY);
    return g_seismo.intervals[latest];
}

/* More pips means lower variance. Up to eight recent non-zero intervals are
 * capped at 8 s so sum, squares, and variance all fit in uint32_t. */
static uint8_t seismo_regularity(void) {
    static const uint32_t LIMITS[7] = {
        2500u, 10000u, 22500u, 40000u, 90000u, 160000u, 360000u
    };
    uint32_t sum = 0u;
    uint32_t sum_squares = 0u;
    uint8_t samples = 0u;
    uint8_t index = g_seismo.head;

    for (uint8_t i = 0u; i < g_seismo.count && samples < 8u; i++) {
        index = (uint8_t)((index + SEISMO_CAPACITY - 1u) % SEISMO_CAPACITY);
        uint16_t interval = g_seismo.intervals[index];
        if (interval == 0u) continue;
        uint32_t value = interval > 8000u ? 8000u : (uint32_t)interval;
        sum += value;
        sum_squares += value * value;
        samples++;
    }

    if (samples < 2u) return 0u;
    uint32_t mean = sum / samples;
    uint32_t mean_square = sum_squares / samples;
    uint32_t mean_squared = mean * mean;
    uint32_t variance = mean_square > mean_squared
                      ? mean_square - mean_squared : 0u;

    uint8_t score = 8u;
    for (uint8_t i = 0u; i < 7u; i++) {
        if (variance <= LIMITS[i]) break;
        score = (uint8_t)(7u - i);
    }
    return score;
}

static bool seismo_burst(const kso_state_t *s) {
    if (g_seismo.count == 0u) return false;
    uint32_t since_press = s->now_ms - s->last_press_ms;
    if (since_press > 1500u) return false;
    uint16_t latest = seismo_latest_interval();
    return s->wpm >= 20u || since_press <= 300u
        || (latest > 0u && latest <= 400u);
}

static void format_u32(char *buf, uint32_t value) {
    char reverse[10];
    uint8_t n = 0u;
    if (value == 0u) reverse[n++] = '0';
    while (value > 0u) {
        reverse[n++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    for (uint8_t i = 0u; i < n; i++) buf[i] = reverse[n - 1u - i];
    buf[n] = '\0';
}

static void draw_scaled_centered(kso_canvas_t *c, int cx, int y,
                                 const char *text, int scale) {
    int len = (int)strlen(text);
    if (len == 0) return;
    int width = len * 6 * scale - scale;
    int start_x = cx - width / 2;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch < 32u || ch > 126u) ch = '?';
        const uint8_t *glyph = KSO_FONT_5X7[ch - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((glyph[col] & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, start_x + i * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static int seismo_spike_height(uint16_t interval) {
    if (interval == 0u) return 6;       /* first observed press: no interval */
    uint32_t value = interval > 1000u ? 1000u : (uint32_t)interval;
    return 4 + (int)((1000u - value) * 38u / 1000u);
}

static int seismo_trace_x(uint32_t age_ms) {
    uint32_t offset = age_ms / SEISMO_MS_PER_PX;
    if (offset > 62u) return -1;
    return 62 - (int)offset;
}

static void draw_time_grid(kso_canvas_t *c, uint32_t now_ms) {
    int scroll = (int)((now_ms / SEISMO_MS_PER_PX) % 8u);
    for (int x = 62 - scroll; x >= 0; x -= 8) {
        for (int y = 28; y <= 108; y += 4) kso_px(c, x, y, true);
    }
}

static void draw_event(kso_canvas_t *c, int x, uint16_t interval,
                       uint8_t side, bool bright) {
    int height = seismo_spike_height(interval);
    if (side == SEISMO_SIDE_LEFT) {
        int top = SEISMO_BASELINE_Y - height;
        kso_vline(c, x, top, height + 1, true);
        kso_hline(c, x - 1, top, 3, true);
        if (bright) kso_vline(c, x - 1, top, height + 1, true);
    } else if (side == SEISMO_SIDE_RIGHT) {
        int down = height * 2 / 3;
        if (down < 4) down = 4;
        int bottom = SEISMO_BASELINE_Y + down;
        kso_vline(c, x, SEISMO_BASELINE_Y, down + 1, true);
        kso_hline(c, x - 1, bottom, 3, true);
        if (bright) kso_vline(c, x + 1, SEISMO_BASELINE_Y, down + 1, true);
    } else {
        int half = height / 2;
        if (half < 3) half = 3;
        kso_vline(c, x, SEISMO_BASELINE_Y - half, half * 2 + 1, true);
        if (bright) {
            kso_px(c, x - 1, SEISMO_BASELINE_Y, true);
            kso_px(c, x + 1, SEISMO_BASELINE_Y, true);
        }
    }
    if (bright) kso_fill_circle(c, x, SEISMO_BASELINE_Y, 1, true);
}

static void draw_trace(kso_canvas_t *c, const kso_state_t *s) {
    draw_time_grid(c, s->now_ms);
    kso_hline(c, 0, SEISMO_BASELINE_Y, 63, true);

    if (g_seismo.count == 0u) {
        kso_fill_rect(c, 15, 48, 34, 13, false);
        kso_rect(c, 15, 48, 34, 13, true);
        kso_draw_text_centered(c, 32, 51, "READY", true);
        return;
    }

    uint32_t latest_age = s->now_ms - s->last_press_ms;
    uint32_t age = latest_age;
    uint8_t index = g_seismo.head;
    for (uint8_t i = 0u; i < g_seismo.count; i++) {
        index = (uint8_t)((index + SEISMO_CAPACITY - 1u) % SEISMO_CAPACITY);
        int x = seismo_trace_x(age);
        if (x < 0) break;
        bool bright = i == 0u && latest_age <= 300u;
        draw_event(c, x, g_seismo.intervals[index], g_seismo.sides[index], bright);
        uint32_t step = g_seismo.intervals[index];
        if (age > UINT32_MAX - step) break;
        age += step;
    }
}

static void draw_playhead(kso_canvas_t *c, uint32_t now_ms) {
    kso_vline(c, 63, 26, 84, true);
    kso_hline(c, 60, 26, 4, true);
    kso_hline(c, 60, 109, 4, true);
    int offset = kso_sin32(now_ms / 140u) * 30 / 127;
    kso_fill_circle(c, 61, SEISMO_BASELINE_Y + offset, 1, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "SEISMO", true);
    kso_draw_text_centered(c, 32, 13, "L:UP R:DN", true);
    kso_hline(c, 2, 23, 60, true);

    draw_trace(c, s);
    draw_playhead(c, s->now_ms);

    kso_hline(c, 2, 112, 60, true);
    char number[11];
    kso_draw_text(c, 2, 119, "L", true);
    format_u32(number, s->left_presses % 1000u);
    kso_draw_text(c, 10, 119, number, true);
    kso_draw_text(c, 34, 119, "R", true);
    format_u32(number, s->right_presses % 1000u);
    kso_draw_text(c, 42, 119, number, true);
}

static void draw_rhythm(kso_canvas_t *c, const kso_state_t *s,
                        uint8_t regularity, bool burst) {
    int amplitude = burst ? 3 + regularity / 2 : 1;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        uint32_t phase = s->now_ms / 110u + (uint32_t)x * 2u;
        int y = 119 + kso_sin32(phase) * amplitude / 127;
        kso_px(c, x, y, true);
        if (burst && regularity >= 6u) kso_px(c, x, y + 1, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char number[11];
    uint16_t latest = seismo_latest_interval();
    uint8_t regularity = seismo_regularity();
    bool burst = seismo_burst(s);

    kso_draw_text_centered(c, 32, 2, "INTERVAL", true);
    kso_draw_text_centered(c, 32, 13, "LATEST ms", true);
    if (latest == 0u) {
        draw_scaled_centered(c, 32, 24, "--", 2);
    } else {
        format_u32(number, latest);
        draw_scaled_centered(c, 32, 24, number, 2);
    }

    kso_draw_text_centered(c, 32, 46, "REGULARITY", true);
    for (uint8_t i = 0u; i < 8u; i++) {
        int x = 2 + i * 8;
        if (i < regularity) kso_fill_rect(c, x, 56, 5, 8, true);
        else kso_rect(c, x, 56, 5, 8, true);
    }

    kso_draw_text(c, 2, 73, "WPM", true);
    format_u32(number, s->wpm);
    draw_scaled_centered(c, 45, 68, number, 2);

    if (burst) {
        kso_fill_round_rect(c, 2, 90, 60, 15, 4, true);
        kso_draw_text_centered(c, 32, 94, "BURST", false);
    } else {
        kso_round_rect(c, 2, 90, 60, 15, 4, true);
        kso_draw_text_centered(c, 32, 94, "IDLE", true);
    }

    draw_rhythm(c, s, regularity, burst);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    seismo_update(s);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
