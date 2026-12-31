// Animation: balanced
/*
 * PoC 6 — "Rain shower + digital rain" (OLED 64x128, Sofle Choc Pro).
 *
 * Ambient weather scene, fully deterministic from now_ms. Balanced mode:
 * ~10 fps while active, throttles to 2 fps when idle, sleeps after 60 s —
 * right for an ambient scene that also carries occasional lightning.
 *
 * Left:  puffy cloud + rain streaks with ground splashes + "RAIN" label.
 *        About one 1.6 s slot in six carries a double-strobe full-screen
 *        lightning flash. Rain speed and wind slant follow wpm.
 * Right: matrix-style digital rain — 8 glyph columns with bright heads and
 *        dim trails falling at per-column speeds (typing speeds them up),
 *        plus a "MATRIX" chip at the bottom.
 */
#include "oled_canvas.h"

#define RAIN_DROPS 22
#define MX_COLS 8
#define MX_ROWS 16   /* 128 px / 8 px glyph cells */
#define MX_TRAIL 5

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

static uint8_t seed8(int i, uint32_t salt) {
    return (uint8_t)(hash32((uint32_t)i * 2654435761u + salt) >> 24);
}

/* Lightning flash schedule: ~1 slot in 6 of 1.6 s gets a double strobe.
   Phase: 0 = none, 1 = strobe on, 2 = gap, 3 = strobe on again. */
static int flash_phase(uint32_t now_ms) {
    uint32_t slot = now_ms / 1600u;
    uint32_t h = hash32(slot ^ 0x9e3779b9u);
    if ((h & 7u) != 3u) return 0;
    uint32_t t = now_ms % 1600u;
    if (t < 70u) return 1;
    if (t < 120u) return 2;
    if (t < 200u) return 3;
    return 0;
}

/* Puffy cloud centered at (cx, cy). */
static void cloud(kso_canvas_t *c, int cx, int cy) {
    kso_fill_circle(c, cx - 10, cy + 3, 7, true);
    kso_fill_circle(c, cx, cy, 9, true);
    kso_fill_circle(c, cx + 10, cy + 3, 7, true);
    kso_fill_rect(c, cx - 15, cy + 2, 30, 7, true);
}

/* Rain streaks falling through y0..y1 with splashes on the ground line y1.
   Speed and slant (wind) grow with wpm. base_ms = ms per tick. */
static void rain_streaks(kso_canvas_t *c, const kso_state_t *s,
                         int y0, int y1, int count, uint32_t base_ms) {
    int span = y1 - y0;
    if (span <= 4) return;
    uint32_t tick = (s->now_ms / base_ms) % 8192u;   /* bounded, no overflow */
    int wind = (int)s->wpm / 24;
    for (int i = 0; i < count; i++) {
        uint8_t sd = seed8(i, 97u);
        int v = 2 + (int)(sd % 4u) + (int)(s->wpm / 40u);
        uint32_t ph = (tick * (uint32_t)v + (uint32_t)sd * 61u) % (uint32_t)span;
        int x0 = (int)(sd % 64u);
        if (ph >= (uint32_t)(span - 4)) {
            /* splash: 3 px dash on the ground line */
            int sx = x0 + wind;
            kso_px(c, sx, y1, true);
            kso_px(c, sx - 1, y1, true);
            kso_px(c, sx + 1, y1, true);
        } else {
            int y = y0 + (int)ph;
            kso_line(c, x0, y, x0 + wind, y + 3, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "RAIN", true);
    cloud(c, 32, 20);
    rain_streaks(c, s, 34, 116, RAIN_DROPS, 26u);
    kso_hline(c, 0, 118, 64, true);
    /* sheet lightning: double-strobe full-screen flash */
    int ph = flash_phase(s->now_ms);
    if (ph == 1 || ph == 3) {
        kso_fill_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    static const char HEAD[8] = {'@', '%', '#', '*', 'M', '0', 'W', 'X'};
    static const char DIM[4]  = {'.', ':', '\'', '|'};
    for (int col = 0; col < MX_COLS; col++) {
        uint8_t sd = seed8(100 + col, 555u);
        int step = 70 + (int)(sd % 5u) * 18 - (int)s->wpm / 6;
        if (step < 38) step = 38;                 /* typing speeds the rain */
        uint32_t n = (s->now_ms / (uint32_t)step) % (uint32_t)(MX_ROWS + MX_TRAIL + 2);
        int cell = (int)n + (int)(sd % 3u) - MX_TRAIL;
        int x = col * 8 + 1;
        if (cell >= 0 && cell < MX_ROWS) {
            kso_draw_char(c, x, cell * 8, HEAD[(sd + (unsigned)n) & 7u], true);
        }
        for (int t = 1; t <= MX_TRAIL; t++) {
            int tc = cell - t;
            if (tc < 0 || tc >= MX_ROWS) continue;
            kso_draw_char(c, x, tc * 8, DIM[(sd + (unsigned)t) & 3u], true);
        }
    }
    /* bottom label chip, knocked out of the rain */
    kso_fill_rect(c, 14, 117, 36, 10, false);
    kso_draw_text_centered(c, 32, 118, "MATRIX", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
