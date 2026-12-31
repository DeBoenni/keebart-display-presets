// Animation: balanced
/*
 * PoC 212 — "Manga Speed Lines" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the radial lines pulse continuously; burst amplitude comes
 * from press recency (last_press_ms) and the dashed interleave spoke count
 * from wpm, so the panel calms down when typing stops.
 *
 * Left:  24 radial manga speed lines pulsing behind a big 3x-scaled last-key
 *        glyph; an anger mark pops beside the glyph when typing energy is
 *        high, and wpm adds dashed interleave spokes (density).
 * Right: a big chibi face whose eyebrows raise with press recency, pupils
 *        wander, blinks on a slow clock, shows an anger mark when energy is
 *        high, plus a WPM strip along the bottom.
 */
#include "oled_canvas.h"

/* ms since the last press; saturates when no usable timestamp exists. */
static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 60000u;
    return s->now_ms - s->last_press_ms;
}

/* Burst amplitude 0..10, strongest right after a keypress. */
static int burst_amp(const kso_state_t *s) {
    uint32_t d = since_press(s);
    if (d >= 1500u) return 0;
    return (int)((1500u - d) / 150u);
}

/* Typing energy 0..8 from wpm + recency. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 16 + burst_amp(s) / 4;
    if (e > 8) e = 8;
    return e;
}

/* One 5x7 glyph blown up scale x (each font pixel a scale x scale block). */
static void draw_glyph(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

/* Solid radial spoke from radius r0 to r1 at 32-step angle a (0..31). */
static void spoke(kso_canvas_t *c, int cx, int cy, int a, int r0, int r1) {
    int ux = kso_sin32((uint32_t)a);
    int uy = -kso_sin32((uint32_t)a + 8u);
    kso_line(c, cx + ux * r0 / 127, cy + uy * r0 / 127,
                cx + ux * r1 / 127, cy + uy * r1 / 127, true);
}

/* Dashed radial spoke (every other radius step). */
static void spoke_dashed(kso_canvas_t *c, int cx, int cy, int a, int r0, int r1) {
    int ux = kso_sin32((uint32_t)a);
    int uy = -kso_sin32((uint32_t)a + 8u);
    for (int r = r0; r <= r1; r += 2) {
        kso_px(c, cx + ux * r / 127, cy + uy * r / 127, true);
    }
}

/* Anger mark: filled blob with a plus carved out. */
static void anger_mark(kso_canvas_t *c, int x, int y) {
    kso_fill_rect(c, x, y, 10, 10, true);
    kso_vline(c, x + 5, y + 3, 4, false);
    kso_hline(c, x + 3, y + 5, 6, false);
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 60;
    int burst = burst_amp(s);
    int wpm = s->wpm > 120 ? 120 : (int)s->wpm;

    /* 24 main radial lines with pulsing length */
    for (int i = 0; i < 24; i++) {
        int a = (i * 32) / 24;
        int pulse = kso_sin32(s->now_ms / 70u + (uint32_t)i * 5u);
        int r0 = 14 + (kso_sin32(s->now_ms / 130u + (uint32_t)i * 3u) * 2) / 127;
        int len = 12 + pulse * (6 + burst) / 127;
        if (len < 4) len = 4;
        spoke(c, cx, cy, a, r0, r0 + len);
    }

    /* wpm-driven density: interleaved dashed spokes */
    int ndash = wpm / 5;                            /* 0..24 */
    for (int j = 0; j < ndash; j++) {
        int a = (j * 32) / ndash + 2;               /* ndash > 0 inside loop */
        spoke_dashed(c, cx, cy, a, 10, 16 + wpm / 12);
    }

    /* big 3x last-key glyph in the middle */
    char ch = s->last_key[0] ? s->last_key[0] : '#';
    draw_glyph(c, cx - 7, cy - 10, ch, 3, true);

    if (energy_of(s) >= 5) anger_mark(c, 44, 34);

    kso_draw_text_centered(c, 32, 2, "SPEED", true);
    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
}

/* Circle outline of radius r. */
static void face_ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= (r - 1) * (r - 1)) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cx = 32, cy = 56;
    int burst = burst_amp(s);
    int energy = energy_of(s);
    bool blink = (s->now_ms % 2800u) < 160u;

    face_ring(c, cx, cy, 24);
    /* hair tuft wiggles */
    int tuft = kso_sin32(s->now_ms / 180u) / 64;
    kso_px(c, cx - 2 + tuft, cy - 25, true);
    kso_px(c, cx - 1 + tuft, cy - 26, true);
    kso_px(c, cx + tuft, cy - 25, true);

    /* eyebrows: lower (angrier) with burst */
    int brow = 2 - burst / 4;
    kso_hline(c, cx - 12, cy - 9 - brow, 7, true);
    kso_hline(c, cx + 6, cy - 9 - brow, 7, true);

    /* eyes: blink, or look sideways */
    if (blink) {
        kso_hline(c, cx - 11, cy, 6, true);
        kso_hline(c, cx + 5, cy, 6, true);
    } else {
        int look = kso_sin32(s->now_ms / 240u) / 32;   /* -3..3 */
        kso_fill_rect(c, cx - 11 + look, cy - 4, 6, 8, true);
        kso_fill_rect(c, cx + 5 + look, cy - 4, 6, 8, true);
    }

    /* mouth: gritted teeth when energy high, smile otherwise */
    if (energy >= 5) {
        kso_rect(c, cx - 8, cy + 8, 16, 7, true);
        kso_vline(c, cx - 4, cy + 8, 7, true);
        kso_vline(c, cx, cy + 8, 7, true);
        kso_vline(c, cx + 4, cy + 8, 7, true);
    } else {
        kso_px(c, cx - 7, cy + 9, true); kso_px(c, cx - 5, cy + 11, true);
        kso_px(c, cx - 3, cy + 12, true); kso_px(c, cx - 1, cy + 12, true);
        kso_px(c, cx + 1, cy + 12, true); kso_px(c, cx + 3, cy + 12, true);
        kso_px(c, cx + 5, cy + 11, true); kso_px(c, cx + 7, cy + 9, true);
    }

    if (energy >= 5) anger_mark(c, 50, 26);

    /* sweat drop while the burst is high */
    if (burst >= 8) {
        int sy = 30 + (int)((s->now_ms / 150u) % 6u);
        kso_px(c, 12, sy, true);
        kso_px(c, 11, sy + 1, true); kso_px(c, 12, sy + 1, true); kso_px(c, 13, sy + 1, true);
    }

    /* calm cheeks */
    if (energy < 3) {
        kso_hline(c, cx - 16, cy + 6, 4, true);
        kso_hline(c, cx - 15, cy + 8, 4, true);
        kso_hline(c, cx + 12, cy + 6, 4, true);
        kso_hline(c, cx + 11, cy + 8, 4, true);
    }

    kso_hline(c, 4, 96, 56, true);
    kso_draw_text(c, 4, 104, "WPM", true);
    draw_wpm3(c, 26, 104, s->wpm);
    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_draw_text_centered(c, 32, 116, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
