// Animation: balanced
/*
 * PoC 56 — "Heart Curve" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Parametric heart after TurtleAnimations
 * legacy/arametric_heart.py: x = 15 sin^3 k, y = 12 cos k - 5 cos 2k
 * - 2 cos 3k - cos 4k, integerized with kso_sin32 (sin^3 kept in 127-based
 * fixed point: 15*s^3/127^3).
 *
 * Left:  heart outline drawn beat by beat — a pen walks the curve a few more
 *        points every frame and loops, with a BEAT counter from now_ms.
 * Right: filled heart (scanline even-odd fill) whose scale pulses with WPM,
 *        plus BPM digits derived from WPM.
 */
#include "oled_canvas.h"

static uint32_t ph_deg(uint32_t deg) {
    return (deg % 360u) * 8u / 90u;
}

/* Heart point at parameter kdeg (deg), scaled by pct percent, y up. */
static void heart_pt(uint32_t kdeg, int pct, int *x, int *y) {
    int s  = kso_sin32(ph_deg(kdeg));
    int c1 = kso_sin32(ph_deg(kdeg + 90u));
    int c2 = kso_sin32(ph_deg(2u * kdeg + 90u));
    int c3 = kso_sin32(ph_deg(3u * kdeg + 90u));
    int c4 = kso_sin32(ph_deg(4u * kdeg + 90u));
    int x0 = 15 * s * s * s / 2048383;          /* 15*sin^3 k, -15..15 (127^3) */
    int y0 = (12 * c1 - 5 * c2 - 2 * c3 - c4) / 127;  /* -20..20 */
    *x = 32 + x0 * pct / 100;
    *y = 64 - y0 * pct / 100;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t n = 8u + (s->now_ms / 30u) % 180u;   /* pen progress 8..187 */
    int px, py;
    heart_pt(0u, 130, &px, &py);
    for (uint32_t i = 1u; i <= n; i++) {
        int x, y;
        heart_pt(i * 2u, 130, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    kso_fill_circle(c, px, py, 2, true);
    uint32_t v = (s->now_ms / 800u) % 1000u;
    char b[9];
    b[0] = 'B'; b[1] = 'E'; b[2] = 'A'; b[3] = 'T'; b[4] = ' ';
    b[5] = (char)('0' + (v / 100u) % 10u);
    b[6] = (char)('0' + (v / 10u) % 10u);
    b[7] = (char)('0' + v % 10u);
    b[8] = '\0';
    kso_draw_text_centered(c, 32, 116, b, true);
}

/* Scratch polygon for the scanline fill; fully rewritten every frame. */
static int16_t hxs[181];
static int16_t hys[181];

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int pct = 100 + (int)s->wpm * kso_sin32(s->now_ms / 25u) / 127;
    if (pct < 20) pct = 20;
    if (pct > 190) pct = 190;
    for (uint32_t i = 0u; i <= 180u; i++) {
        int x, y;
        heart_pt(i * 2u, pct, &x, &y);
        hxs[i] = (int16_t)x;
        hys[i] = (int16_t)y;
    }
    /* scanline even-odd fill (y2-y1 is never 0 inside the crossing branch) */
    int ylo = 64 - 20 * pct / 100 - 2;
    int yhi = 64 + 20 * pct / 100 + 2;
    for (int y = ylo; y <= yhi; y++) {
        int xs[16];
        int cnt = 0;
        for (uint32_t i = 0u; i < 180u; i++) {
            int y1 = hys[i], y2 = hys[i + 1u];
            if ((y1 <= y) != (y2 <= y)) {
                int x1 = hxs[i], x2 = hxs[i + 1u];
                int xi = x1 + (x2 - x1) * (y - y1) / (y2 - y1);
                if (cnt < 16) xs[cnt++] = xi;
            }
        }
        for (int a = 1; a < cnt; a++) {
            int v = xs[a], b2 = a - 1;
            while (b2 >= 0 && xs[b2] > v) { xs[b2 + 1] = xs[b2]; b2--; }
            xs[b2 + 1] = v;
        }
        for (int a = 0; a + 1 < cnt; a += 2) {
            kso_hline(c, xs[a], y, xs[a + 1] - xs[a] + 1, true);
        }
    }
    kso_draw_text_centered(c, 32, 4, "HEART", true);
    uint32_t bpm = 50u + (uint32_t)s->wpm * 3u / 2u;
    char b[8];
    b[0] = 'B'; b[1] = 'P'; b[2] = 'M'; b[3] = ' ';
    b[4] = (char)('0' + (bpm / 100u) % 10u);
    b[5] = (char)('0' + (bpm / 10u) % 10u);
    b[6] = (char)('0' + bpm % 10u);
    b[7] = '\0';
    kso_draw_text_centered(c, 32, 116, b, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
