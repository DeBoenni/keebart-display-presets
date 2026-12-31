// Animation: always
/*
 * PoC — "Outrun Grid" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-on synthwave sunset, fully stateless: every pixel derives from
 * now_ms (and wpm on the right half), so the same (state, now_ms) always
 * renders the same frame and a now_ms jump simply reseeds the animation.
 *
 * Both halves: horizon line at y=72; sun disc r=20 at (32,46) with three
 * cleared slats and a checkerboard-dithered lower half; sparse hash-placed
 * stars twinkle slowly above the horizon. Below it a perspective grid:
 * horizontal rows at y = 72 + 54*2048/D for depths D that halve each phase
 * cycle (D clamped >= 64), so rows flow downward toward the viewer, plus
 * fan lines from the vanishing point (32,72) to bottom-edge x positions.
 *
 * Left half:  grid + "OUTRUN" label; the fan sweeps to bottom x -44..20.
 * Right half: grid + WPM digits; the fan sweeps to bottom x 8..72 and
 *             wpm > 60 doubles the grid phase speed.
 */
#include "oled_canvas.h"

#define HORIZON_Y  72
#define SUN_CX     32
#define SUN_CY     46
#define SUN_R      20
#define ROW_SCALE  (54 * 2048) /* row y-offset = ROW_SCALE / D */
#define D_BASE     65536u      /* depth of the newest row at phase 0 */
#define PHASE_MAX  1024u       /* phase steps per depth halving */
#define D_MIN      64u         /* depth clamp: never a zero divide */

/* Half-chord of the sun circle at dy rows off center (integer sqrt). */
static int sun_chord(int dy) {
    int hw = SUN_R;
    while (hw > 0 && hw * hw + dy * dy > SUN_R * SUN_R) hw--;
    return hw;
}

/* Sun disc: solid, then a checkerboard dither on the lower half, then three
 * cleared slats (3, 2 and 3 px tall) cut through the lower half. */
static void draw_sun(kso_canvas_t *c) {
    kso_fill_circle(c, SUN_CX, SUN_CY, SUN_R, true);
    for (int dy = 1; dy <= SUN_R; dy++) {
        int y = SUN_CY + dy;
        int hw = sun_chord(dy);
        for (int dx = -hw; dx <= hw; dx++) {
            if (((SUN_CX + dx + y) & 1) != 0) kso_px(c, SUN_CX + dx, y, false);
        }
    }
    static const int SLATS[3][2] = {{48, 3}, {55, 2}, {61, 3}};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < SLATS[i][1]; j++) {
            int hw = sun_chord(SLATS[i][0] + j - SUN_CY);
            kso_hline(c, SUN_CX - hw, SLATS[i][0] + j, 2 * hw + 1, false);
        }
    }
}

/* Sparse stars above the horizon: hash-fixed positions, slow sine twinkle
 * so different stars fade in and out over ~20 s. */
static void draw_stars(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = (i * 2654435761u + 0x9e3779b9u) >> 16;
        int x = (int)(h & 63u);
        int y = 2 + (int)((h >> 6) & 63u);
        int dx = x - SUN_CX;
        int dy = y - SUN_CY;
        if (dx * dx + dy * dy < (SUN_R + 3) * (SUN_R + 3)) continue; /* off the sun */
        if (kso_sin32(now_ms / 700u + i * 5u) > 30) kso_px(c, x, y, true);
    }
}

/* Perspective rows. Every PHASE_MAX phase steps (about 1 s) all depths
 * halve, and the phase interpolates the halving so rows flow continuously
 * downward: D_new = D_BASE * 2048 / (2048 + 2*phase), then D = D_new >> k.
 * `speed` multiplies the phase advance: 1 = normal, 2 = doubled. */
static void draw_grid_rows(kso_canvas_t *c, uint32_t now_ms, uint32_t speed) {
    uint32_t phase = (now_ms * speed) % PHASE_MAX;
    uint32_t d_new = (D_BASE * 2048u) / (2048u + 2u * phase);
    for (int k = 0; k < 10; k++) {
        uint32_t d = d_new >> (unsigned)k;
        if (d < D_MIN) d = D_MIN;
        int y = HORIZON_Y + (int)(ROW_SCALE / d);
        if (y > 127) break; /* deeper rows are already off-canvas */
        kso_hline(c, 0, y, (int)KSO_WIDTH, true);
    }
}

/* Fan lines from the vanishing point (32, HORIZON_Y) to bottom-edge x
 * positions spread over [x0, x1]; the span differs per half so the two
 * displays read as one mirrored world side by side. */
static void draw_fan(kso_canvas_t *c, int x0, int x1) {
    for (int i = 0; i < 7; i++) {
        int xb = x0 + i * (x1 - x0) / 6;
        kso_line(c, SUN_CX, HORIZON_Y, xb, 127, true);
    }
}

/* WPM as 2x-scaled digits centered in the sky above the sun. */
static void draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    int x0 = SUN_CX - (3 * 12 - 2) / 2; /* three glyphs: 10 px + 2 gap each */
    for (int i = 0; i < 3; i++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)n[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((g[col] & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x0 + i * 12 + col * 2, 11 + row * 2, 2, 2, true);
                }
            }
        }
    }
}

/* Shared synthwave scene; per-half fan span and grid phase speed. */
static void draw_scene(kso_canvas_t *c, const kso_state_t *s,
                       int fan_x0, int fan_x1, uint32_t ms_per_step) {
    draw_stars(c, s->now_ms);
    draw_sun(c);
    kso_hline(c, 0, HORIZON_Y, (int)KSO_WIDTH, true);
    draw_fan(c, fan_x0, fan_x1);
    draw_grid_rows(c, s->now_ms, ms_per_step);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    draw_scene(c, s, -44, 20, 1u);
    kso_draw_text_centered(c, SUN_CX, 8, "OUTRUN", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* wpm > 60 doubles the grid phase speed. */
    draw_scene(c, s, 8, 72, s->wpm > 60u ? 2u : 1u);
    kso_draw_text_centered(c, SUN_CX, 2, "WPM", true);
    draw_wpm(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
