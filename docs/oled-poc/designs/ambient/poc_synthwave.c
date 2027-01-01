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
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms and the grid phase advances once per 100 ms frame.
 *   HERO    — a sun surge every 6000 ms: 100 ms anticipation (the disc
 *             shrinks 1 px), a 500 ms ease-out swell (+2 px), a 300 ms hold,
 *             a 400 ms ease-in-out settle — plus two halo rings that expand
 *             on ease-out curves, staggered 100 ms apart (follow-through),
 *             fading through Bayer dither as they travel.
 *   SUPPORT — the sun also breathes +-1 px on a slow sine (naturally eased);
 *             the grid rows flow linearly on purpose (continuous loop, the
 *             one case the spec exempts) but quantized to 100 ms frames.
 *   TEXTURE — stars twinkle through Bayer dither density (was binary
 *             on/off); the sun's lower half keeps its checkerboard dither;
 *             the fan lines and horizon stay still anchors.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define HORIZON_Y  72
#define SUN_CX     32
#define SUN_CY     46
#define SUN_R      20
#define ROW_SCALE  (54 * 2048) /* row y-offset = ROW_SCALE / D */
#define D_BASE     65536u      /* depth of the newest row at phase 0 */
#define PHASE_MAX  1024u       /* phase steps per depth halving */
#define D_MIN      64u         /* depth clamp: never a zero divide */
#define SW_CYCLE   6000u

/* Surge envelope in px of sun radius; e = ms into the 6000 ms cycle.
 * [0,100) anticipation -1, [100,600) ease-out swell -1 -> +2,
 * [600,900) hold +2, [900,1300) ease-in-out settle -> 0, else rest. */
static int sun_surge(uint32_t e) {
    if (e < 100u) return -1;                       /* anticipation */
    if (e < 600u) {
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -1 + (3 * t) / 256;
    }
    if (e < 900u) return 2;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 2 - (2 * t) / 256;
    }
    return 0;
}

/* Half-chord of the sun circle at dy rows off center (integer sqrt). */
static int sun_chord(int dy, int r) {
    int hw = r;
    while (hw > 0 && hw * hw + dy * dy > r * r) hw--;
    return hw;
}

/* Sun disc: solid, then a checkerboard dither on the lower half, then three
 * cleared slats (3, 2 and 3 px tall) cut through the lower half. */
static void draw_sun(kso_canvas_t *c, int r) {
    kso_fill_circle(c, SUN_CX, SUN_CY, r, true);
    for (int dy = 1; dy <= r; dy++) {
        int y = SUN_CY + dy;
        int hw = sun_chord(dy, r);
        for (int dx = -hw; dx <= hw; dx++) {
            if (((SUN_CX + dx + y) & 1) != 0) kso_px(c, SUN_CX + dx, y, false);
        }
    }
    static const int SLATS[3][2] = {{48, 3}, {55, 2}, {61, 3}};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < SLATS[i][1]; j++) {
            int hw = sun_chord(SLATS[i][0] + j - SUN_CY, r);
            kso_hline(c, SUN_CX - hw, SLATS[i][0] + j, 2 * hw + 1, false);
        }
    }
}

/* HERO halo: two dithered rings expand on ease-out curves above the
 * horizon, the second 100 ms behind the first (follow-through). */
static void sun_halo(kso_canvas_t *c, uint32_t now, int base_r) {
    uint32_t cyc = now % SW_CYCLE;
    for (int k = 0; k < 2; k++) {
        uint32_t e = (cyc + SW_CYCLE - (uint32_t)k * 100u) % SW_CYCLE;
        if (e >= 700u) continue;                 /* each ring lives 700 ms */
        int t = ease_out((int)(e * 256u / 700u));
        int r = base_r + 2 + (12 * t) / 256;
        int level = 16 - (int)(e * 16u / 700u);
        for (uint32_t a = 0u; a < 32u; a += 2u) {
            int hx = SUN_CX + kso_sin32(a) * r / 127;
            int hy = SUN_CY + kso_sin32(a + 8u) * r / 127;
            if (hy < HORIZON_Y) px_dither(c, hx, hy, level);
        }
    }
}

/* Sparse stars above the horizon: hash-fixed positions, twinkling through
 * Bayer dither density on a quantized 700 ms sine (TEXTURE). */
static void draw_stars(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 14u; i++) {
        uint32_t h = (i * 2654435761u + 0x9e3779b9u) >> 16;
        int x = (int)(h & 63u);
        int y = 2 + (int)((h >> 6) & 63u);
        int dx = x - SUN_CX;
        int dy = y - SUN_CY;
        if (dx * dx + dy * dy < (SUN_R + 3) * (SUN_R + 3)) continue; /* off the sun */
        int level = 8 + kso_sin32(now_ms / 700u + i * 5u) * 8 / 127;
        px_dither(c, x, y, level);
    }
}

/* Perspective rows. Every PHASE_MAX phase steps all depths halve, and the
 * phase interpolates the halving so rows flow continuously downward:
 * D_new = D_BASE * 2048 / (2048 + 2*phase), then D = D_new >> k.
 * The phase advances once per 100 ms frame (quantized); the flow itself
 * stays linear — a continuous loop, which the spec exempts from easing.
 * `speed` multiplies the phase advance: 1 = normal, 2 = doubled. */
static void draw_grid_rows(kso_canvas_t *c, uint32_t now_ms, uint32_t speed) {
    uint32_t phase = ((now_ms / 100u) * 10u * speed) % PHASE_MAX;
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
 * displays read as one mirrored world side by side. Static anchor. */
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
                       int fan_x0, int fan_x1, uint32_t speed) {
    uint32_t now = s->now_ms;
    /* sun radius: slow sine breath +-1 px plus the 6000 ms surge (HERO) */
    int r = SUN_R + kso_sin32(now / 2000u) / 127 + sun_surge(now % SW_CYCLE);
    if (r < SUN_R - 2) r = SUN_R - 2;

    draw_stars(c, now);
    draw_sun(c, r);
    sun_halo(c, now, r);
    kso_hline(c, 0, HORIZON_Y, (int)KSO_WIDTH, true);
    draw_fan(c, fan_x0, fan_x1);
    draw_grid_rows(c, now, speed);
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
