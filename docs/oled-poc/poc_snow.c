// Animation: balanced
/*
 * PoC 5 — "Snowfall" (OLED 64x128, Sofle Choc Pro).
 *
 * Gentle snowfall, deterministic from now_ms. Balanced mode: ~10 fps while
 * active, throttles when idle. Snowfall speed follows typing (wpm), so the
 * scene calms down when you stop typing.
 *
 * Left:  big six-arm snowflake ornament + falling snow + "SNOW" label.
 * Right: denser snowfall + WPM readout at the bottom.
 */
#include "oled_canvas.h"

#define SNOW_FLAKES 26

static uint8_t snow_seed(int i) {
    uint32_t n = (uint32_t)i * 2654435761u + 97u;
    return (uint8_t)(n >> 24);
}

/* Falling snow between y0..y1; speed in px per 40 ms tick, grows with wpm. */
static void snowfall(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                     int base_speed) {
    int span = y1 - y0;
    if (span <= 0) return;
    uint32_t tick = (s->now_ms / 40u) % 100000u;      /* bounded to avoid overflow */
    int speed = base_speed + (int)s->wpm / 8;
    for (int i = 0; i < SNOW_FLAKES; i++) {
        uint8_t seed = snow_seed(i);
        int x0 = seed % 64;
        int fall = speed + (seed >> 4) % 4;
        int y = y0 + (int)((tick * (uint32_t)fall + (uint32_t)seed * 53u) %
                           (uint32_t)span);
        int sway = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 5u) * 3) / 127;
        int x = x0 + sway;
        if (i % 3 == 0) {
            /* bigger flake: plus shape */
            kso_px(c, x, y, true);
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        } else {
            kso_px(c, x, y, true);
        }
    }
}

/* Six-arm snowflake ornament centered at (cx,cy), arm length r. */
static void snowflake(kso_canvas_t *c, int cx, int cy, int r) {
    /* arms at 90, 30, 150 degrees (and opposites): (dx,dy) pairs */
    static const int8_t ARMS[6][2] = {
        {0, -1}, {7, -4}, {-7, -4}, {0, 1}, {7, 4}, {-7, 4}
    };
    for (int a = 0; a < 6; a++) {
        int ex = cx + ARMS[a][0] * r / 7;
        int ey = cy + ARMS[a][1] * r / 7;
        kso_line(c, cx, cy, ex, ey, true);
        /* small branch ticks near the tip */
        int bx = cx + ARMS[a][0] * r / 7 * 2 / 3;
        int by = cy + ARMS[a][1] * r / 7 * 2 / 3;
        kso_px(c, bx + ARMS[a][1] / 2, by - ARMS[a][0] / 2, true);
        kso_px(c, bx - ARMS[a][1] / 2, by + ARMS[a][0] / 2, true);
    }
    kso_fill_circle(c, cx, cy, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    snowflake(c, 32, 52, 26);
    /* slow shimmer on the ornament tips */
    if (((s->now_ms / 500u) & 1u) == 0u) {
        kso_px(c, 32, 52 - 26, true);
        kso_px(c, 32, 52 + 26, true);
    }
    snowfall(c, s, 0, 30, 2);
    snowfall(c, s, 84, 128, 3);
    kso_draw_text_centered(c, 32, 2, "SNOW", true);
    kso_draw_text_centered(c, 32, 118, "LET IT SNOW", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    snowfall(c, s, 0, 108, 4);
    kso_hline(c, 0, 109, 64, true);
    kso_draw_text(c, 2, 114, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 26, 114, n, true);
    kso_draw_text(c, 44, 114, "FLAKES", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
