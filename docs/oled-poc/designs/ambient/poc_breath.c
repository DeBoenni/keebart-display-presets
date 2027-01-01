// Animation: balanced
/*
 * PoC 38 — "Breathing Guide" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle. A 4 s inhale,
 * 4 s hold and 4 s exhale cycle is read straight out of now_ms, so the guide
 * keeps time without storing anything and does not drift across throttled wakes.
 *
 * Left:  breathing ring, dashed guide ring with a phase marker, phase pips.
 * Right: phase word in a frame, phase time bar, phase ladder, cycle count.
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: the breath ramp itself is now ease_in_out — a natural breath
 *     accelerates mid-inhale and settles at full/empty instead of a robotic
 *     linear triangle; the ease-in start is the anticipation, the ease-out
 *     tail is the follow-through. Fade levels ride ease_out.
 *   Layers: HERO = the breathing ring (the one move the design is about);
 *     SUPPORT = phase marker, phase pips and the phase word, which
 *     Bayer-crossfades over 200ms so the label lands 1-2 frames after the
 *     ring starts moving (follow-through); TEXTURE = the dashed guide ring.
 *   Restraint: the drain bar is telemetry and stays linear (no easing on
 *     status data per spec); the 4s hold is stillness on purpose.
 *   Timing: 4000ms phases, 200ms fades — all multiples of 100ms.
 */
#include "oled_canvas.h"

#define CYCLE_MS 12000u
#define PHASE_MS  4000u
#define R_MIN         9
#define R_MAX        29
#define GUIDE_R     30

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256 + 8u)) * 128) / 127;
}

/* Filled rect plotted through the Bayer matrix (fade level 0..16). */
static void fill_rect_dither(kso_canvas_t *c, int x, int y, int w, int h, int level) {
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (bayer_on(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
        }
    }
}

/* Text plotted through the Bayer matrix so labels can crossfade. */
static void draw_text_dither(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) && bayer_on(x + col, y + row, level)) {
                    kso_px(c, x + col, y + row, true);
                }
            }
        }
    }
}

static void draw_text_dither_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int w = kso_text_width(text);
    draw_text_dither(c, cx - w / 2, y, text, level);
}

static const char PHASE_WORD[3][5] = { "IN", "HOLD", "OUT" };

/* Phase 0..2 plus breath position in permille; exhale counts the ramp down.
 * The ramp is eased with ease_in_out: slow start (anticipation), quick
 * middle, soft landing (follow-through) — a breath, not a triangle wave. */
static void phase_of(const kso_state_t *s, int *idx, int *pm) {
    uint32_t t = s->now_ms % CYCLE_MS;
    int p = (int)(t / PHASE_MS);
    int q = (int)((t % PHASE_MS) * 1000u / PHASE_MS);
    if (p > 2) p = 2;                       /* CYCLE_MS is exactly three phases */
    if (p == 1) q = 1000;                   /* hold sits at full breath */
    if (p == 2) q = 1000 - q;               /* exhale runs the same ramp down */
    q = ease_in_out(q * 256 / 1000) * 1000 / 256;
    *idx = p;
    *pm = q;
}

/* Clamped, so no state snapshot can push the ring out of the well. */
static int radius_of(int pm) {
    int r = R_MIN + (R_MAX - R_MIN) * pm / 1000;
    if (r < R_MIN) r = R_MIN;
    if (r > R_MAX) r = R_MAX;
    return r;
}

/* Midpoint circle outline; dash > 1 leaves gaps between the drawn steps. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int dash) {
    if (r < 2) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        if (dash < 2 || (y % dash) == 0) {
            kso_px(c, cx + x, cy + y, true);
            kso_px(c, cx + y, cy + x, true);
            kso_px(c, cx - y, cy + x, true);
            kso_px(c, cx - x, cy + y, true);
            kso_px(c, cx - x, cy - y, true);
            kso_px(c, cx - y, cy - x, true);
            kso_px(c, cx + y, cy - x, true);
            kso_px(c, cx + x, cy - y, true);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* Hatched fill: one lit row in two, so the bar stays light but still moves. */
static void hatch_fill(kso_canvas_t *c, int x, int y, int w, int h) {
    for (int j = 0; j < h; j += 2) kso_hline(c, x, y + j, w, true);
}

/* Zero-padded three-digit counter, wraps at 1000. */
static void dec3(char *out, uint32_t v) {
    v %= 1000u;
    out[0] = (char)('0' + (int)(v / 100u));
    out[1] = (char)('0' + (int)((v / 10u) % 10u));
    out[2] = (char)('0' + (int)(v % 10u));
    out[3] = '\0';
}

/* Fade level for a 200ms Bayer fade-in that started at the phase boundary. */
static int fade_level(uint32_t in_phase) {
    if (in_phase >= 200u) return 16;
    return ease_out((int)(in_phase * 256u / 200u)) * 16 / 256;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const int cx = 32, cy = 62;
    int idx, pm, i;
    phase_of(s, &idx, &pm);
    uint32_t in_phase = s->now_ms % PHASE_MS;

    /* dashed guide ring marks the full-breath extent */
    ring(c, cx, cy, GUIDE_R, 3);

    /* marker rides the guide ring once per breath cycle */
    uint32_t a = (s->now_ms % CYCLE_MS) * 32u / CYCLE_MS;
    int mx = cx + GUIDE_R * kso_sin32(a) / 127;
    int my = cy - GUIDE_R * kso_sin32(a + 8u) / 127;   /* cos is sin a quarter on */
    kso_fill_circle(c, mx, my, 1, true);

    ring(c, cx, cy, radius_of(pm), 0);
    kso_fill_circle(c, cx, cy, 1, true);

    /* phase pips: the active pip Bayer-fades in over 200ms so each beat
     * lands softly instead of snapping on */
    for (i = 0; i < 3; i++) {
        int x = 18 + i * 11;
        if (i == idx) fill_rect_dither(c, x, 98, 7, 7, fade_level(in_phase));
        else kso_rect(c, x, 98, 7, 7, true);
    }

    kso_draw_text_centered(c, 32, 5, "BREATHE", true);
    kso_draw_text_centered(c, 32, 114, "4 - 4 - 4", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx, pm, i;
    phase_of(s, &idx, &pm);
    uint32_t in_phase = s->now_ms % PHASE_MS;

    kso_round_rect(c, 4, 4, 56, 26, 5, true);
    /* the phase word Bayer-crossfades over 200ms: the old word dissolves out
     * while the new one condenses in — the label lands 1-2 frames after the
     * ring starts moving (follow-through) */
    if (in_phase < 200u) {
        int lvl = fade_level(in_phase);
        draw_text_dither_centered(c, 32, 13, PHASE_WORD[(idx + 2) % 3], 16 - lvl);
        draw_text_dither_centered(c, 32, 13, PHASE_WORD[idx], lvl);
    } else {
        kso_draw_text_centered(c, 32, 13, PHASE_WORD[idx], true);
    }

    /* the bar drains over the phase, so its hatched body moves every frame;
     * telemetry stays linear on purpose (no easing on status data) */
    int w = (int)((PHASE_MS - in_phase) * 56u / PHASE_MS);
    if (w < 2) w = 2;
    kso_rect(c, 4, 38, 56, 20, true);
    hatch_fill(c, 5, 39, w - 2, 18);
    kso_fill_rect(c, 3 + w, 39, 2, 18, true);   /* solid edge of the drain */

    for (i = 0; i < 3; i++) {
        int y = 64 + i * 14;
        if (i == idx) fill_rect_dither(c, 6, y, 6, 6, fade_level(in_phase));
        else kso_rect(c, 6, y, 6, 6, true);
        kso_draw_text(c, 18, y, PHASE_WORD[i], true);
    }

    char n[4];
    dec3(n, s->now_ms / CYCLE_MS);
    kso_draw_text(c, 4, 108, "CYCLE", true);
    kso_draw_text(c, 42, 108, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
