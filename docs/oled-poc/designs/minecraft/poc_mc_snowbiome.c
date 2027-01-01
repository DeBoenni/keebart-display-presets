// Animation: balanced
/*
 * PoC 961 — "Snowy Taiga Biome".
 *
 * Left: pine-tree silhouettes in falling, swaying snow; a drift line along
 *       the bottom accumulates in quantized steps derived from now_ms.
 * Right: a snowman whose bulk grows with total key presses, plus a
 *        temperature readout with a small thermometer gauge.
 *
 * Motion pass: a press that grows the snowman eases the new radius in
 *       over 400 ms (soft landing instead of a snap) and triggers a
 *       1-frame impact dip plus a sine-arc hop. Flakes keep constant
 *       terminal fall speed with sine sway, and each flake fades in at the
 *       top and dissolves through the 4x4 Bayer matrix (kmo_dither_px /
 *       kmo_fade_*_level) as it lands instead of popping at the wrap.
 *       Pines stay static anchors.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define SB_DRIFT_STEP_MS 700u
#define SB_DRIFT_MAX     14

static uint32_t sb_hash(uint32_t i) {
    return (i * 2654435761u + 131u) >> 24;
}

static void sb_draw_i32(kso_canvas_t *c, int x, int y, int v) {
    char buf[12];
    int i = 11;
    uint32_t u;
    buf[i] = '\0';
    if (v < 0) {
        kso_draw_char(c, x, y, '-', true);
        x += 6;
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    if (u == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (u > 0u && i > 0) {
        buf[--i] = (char)('0' + (int)(u % 10u));
        u /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Snowflakes fall to floor_y with a per-flake sway. */
static void sb_snow(kso_canvas_t *c, uint32_t now, int flakes, int floor_y) {
    for (int i = 0; i < flakes; i++) {
        uint32_t h = sb_hash((uint32_t)i * 5u + 7u);
        uint32_t period = 1500u + (h & 7u) * 130u;
        uint32_t age = (now + h * 29u) % period;
        int span = floor_y + 3;
        int y = -3 + (int)(age * (uint32_t)span / period);
        int x = (int)(h % 66u) - 2 + kso_sin32(now / 260u + (uint32_t)i * 7u) * 5 / 127;
        /* flake fades in at the top and dissolves through the Bayer matrix
           as it lands (was a hard pop at the wrap) */
        int lvl = age < 100u ? kmo_fade_in_level(age, 100u)
                : age > period - 150u ? kmo_fade_out_level(age - (period - 150u), 150u)
                : 16;
        kmo_dither_px(c, x, y, lvl);
        if ((h & 4u) != 0u) kmo_dither_px(c, x + 1, y, lvl);
    }
}

/* Three stacked triangle outlines over a short trunk. */
static void sb_pine(kso_canvas_t *c, int tx, int base_y, int h) {
    int layer = h / 3;
    kso_vline(c, tx, base_y - 6, 6, true);
    for (int l = 0; l < 3; l++) {
        int yb = base_y - 6 - l * (layer - 2);
        int half = 4 + (2 - l) * 3;
        int ya = yb - layer;
        kso_line(c, tx, ya, tx - half, yb, true);
        kso_line(c, tx, ya, tx + half, yb, true);
        kso_hline(c, tx - half, yb, 2 * half + 1, true);
    }
}

static void sb_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t steps = s->now_ms / SB_DRIFT_STEP_MS;
    if (steps > (uint32_t)SB_DRIFT_MAX) steps = SB_DRIFT_MAX;
    int top = 122 - (int)steps;

    /* Drift line with 1 px jitter plus sparse packed snow beneath. */
    for (int x = 0; x < 64; x++) {
        int y = top + (int)(sb_hash((uint32_t)x) & 1u);
        kso_px(c, x, y, true);
        if ((x & 3) == 0) kso_px(c, x, y + 3 + (int)(sb_hash((uint32_t)x + 64u) & 1u), true);
    }

    sb_pine(c, 12, top, 26);
    sb_pine(c, 32, top, 32);
    sb_pine(c, 52, top, 24);

    int flakes = 12 + (int)s->wpm / 8;
    if (flakes > 40) flakes = 40;
    sb_snow(c, s->now_ms, flakes, top);
}

static void sb_render_right(kso_canvas_t *c, const kso_state_t *s) {
    int flakes = 6 + (int)s->wpm / 16;
    if (flakes > 14) flakes = 14;
    sb_snow(c, s->now_ms, flakes, 96);

    /* Snowman bulk grows with total key presses. */
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t grow = total / 16u;
    if (grow > 7u) grow = 7u;
    uint32_t dt = s->now_ms - s->last_press_ms;
    /* A press that completes a growth step: ease the new radius in over
     * 400 ms, dip for 1 frame to absorb the impact, then a sine-arc hop. */
    bool growing = total >= 16u && total < 128u && (total & 15u) == 0u && dt < 400u;
    int hop = 0;
    if (growing) {
        if (dt < 100u) hop = 1;
        else hop = -kso_sin32((dt - 100u) * 16u / 300u) * 3 / 127;
    }
    int r1 = 5 + (int)grow;
    if (growing) r1 = 5 + (int)grow - 1 + kmo_ease_out(dt, 400u) / 1000;
    int r2 = r1 * 2 / 3;
    if (r2 < 4) r2 = 4;
    int r3 = r2 * 2 / 3;
    if (r3 < 3) r3 = 3;
    int cx = 24;
    int cy1 = 120 - r1 + hop;
    int cy2 = cy1 - r1 - r2 + 2;
    int cy3 = cy2 - r2 - r3 + 2;
    kso_fill_circle(c, cx, cy1, r1, true);
    kso_fill_circle(c, cx, cy2, r2, true);
    kso_fill_circle(c, cx, cy3, r3, true);

    /* Face carved dark; nose sticks out to the right. */
    kso_px(c, cx - 2, cy3 - 1, false);
    kso_px(c, cx + 2, cy3 - 1, false);
    kso_px(c, cx - 1, cy3 + 2, false);
    kso_px(c, cx, cy3 + 3, false);
    kso_px(c, cx + 1, cy3 + 2, false);
    kso_px(c, cx + r3, cy3, true);
    kso_px(c, cx + r3 + 1, cy3, true);

    /* Stick arms and a top hat. */
    kso_line(c, cx - r2, cy2, cx - r2 - 8, cy2 - 6, true);
    kso_line(c, cx + r2, cy2, cx + r2 + 8, cy2 - 6, true);
    kso_fill_rect(c, cx - 5, cy3 - r3 - 2, 10, 2, true);
    kso_fill_rect(c, cx - 3, cy3 - r3 - 8, 6, 6, true);

    /* Thermometer gauge and numeric temperature readout. */
    int temp = 18 - (int)s->wpm / 4 - (int)s->layer * 2;
    kso_draw_text(c, 2, 14, "TEMP", true);
    sb_draw_i32(c, 2, 24, temp);
    kso_rect(c, 50, 34, 10, 68, true);
    int level = temp + 40;
    if (level < 0) level = 0;
    if (level > 56) level = 56;
    if (level > 0) kso_fill_rect(c, 52, 100 - level, 6, level, true);
    kso_fill_circle(c, 55, 106, 4, true);
    kso_px(c, 55, 106, false);
    kso_draw_text(c, 52, 114, "C", true);

    kso_draw_text_centered(c, 32, 4, s->layer_name[0] ? s->layer_name : "BASE", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) sb_render_left(c, s);
    else sb_render_right(c, s);
}
