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
 */
#include "oled_canvas.h"

#define CYCLE_MS 12000u
#define PHASE_MS  4000u
#define R_MIN         9
#define R_MAX        29
#define GUIDE_R     30

static const char PHASE_WORD[3][5] = { "IN", "HOLD", "OUT" };

/* Phase 0..2 plus breath position in permille; exhale counts the ramp down. */
static void phase_of(const kso_state_t *s, int *idx, int *pm) {
    uint32_t t = s->now_ms % CYCLE_MS;
    int p = (int)(t / PHASE_MS);
    int q = (int)((t % PHASE_MS) * 1000u / PHASE_MS);
    if (p > 2) p = 2;                       /* CYCLE_MS is exactly three phases */
    if (p == 1) q = 1000;                   /* hold sits at full breath */
    if (p == 2) q = 1000 - q;               /* exhale runs the same ramp down */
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const int cx = 32, cy = 62;
    int idx, pm, i;
    phase_of(s, &idx, &pm);

    /* dashed guide ring marks the full-breath extent */
    ring(c, cx, cy, GUIDE_R, 3);

    /* marker rides the guide ring once per breath cycle */
    uint32_t a = (s->now_ms % CYCLE_MS) * 32u / CYCLE_MS;
    int mx = cx + GUIDE_R * kso_sin32(a) / 127;
    int my = cy - GUIDE_R * kso_sin32(a + 8u) / 127;   /* cos is sin a quarter on */
    kso_fill_circle(c, mx, my, 1, true);

    ring(c, cx, cy, radius_of(pm), 0);
    kso_fill_circle(c, cx, cy, 1, true);

    for (i = 0; i < 3; i++) {
        int x = 18 + i * 11;
        if (i == idx) kso_fill_rect(c, x, 98, 7, 7, true);
        else kso_rect(c, x, 98, 7, 7, true);
    }

    kso_draw_text_centered(c, 32, 5, "BREATHE", true);
    kso_draw_text_centered(c, 32, 114, "4 - 4 - 4", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx, pm, i;
    phase_of(s, &idx, &pm);

    kso_round_rect(c, 4, 4, 56, 26, 5, true);
    kso_draw_text_centered(c, 32, 13, PHASE_WORD[idx], true);

    /* the bar drains over the phase, so its hatched body moves every frame */
    uint32_t in_phase = s->now_ms % PHASE_MS;
    int w = (int)((PHASE_MS - in_phase) * 56u / PHASE_MS);
    if (w < 2) w = 2;
    kso_rect(c, 4, 38, 56, 20, true);
    hatch_fill(c, 5, 39, w - 2, 18);
    kso_fill_rect(c, 3 + w, 39, 2, 18, true);   /* solid edge of the drain */

    for (i = 0; i < 3; i++) {
        int y = 64 + i * 14;
        if (i == idx) kso_fill_rect(c, 6, y, 6, 6, true);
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
