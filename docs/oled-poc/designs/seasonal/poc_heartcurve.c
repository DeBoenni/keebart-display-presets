// Animation: balanced
/*
 * PoC 56 — "Heart Curve" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Parametric heart after TurtleAnimations
 * legacy/arametric_heart.py: x = 15 sin^3 k, y = 12 cos k - 5 cos 2k
 * - 2 cos 3k - cos 4k, integerized with kso_sin32 (sin^3 kept in 127-based
 * fixed point: 15*s^3/127^3).
 *
 * Left:  heart outline drawn beat by beat — a pen walks the curve on an
 *        eased 8 s draw/hold/un-draw/hold cycle with a dithered trail,
 *        with a BEAT counter from now_ms.
 * Right: filled heart (scanline even-odd fill) whose scale pulses on an
 *        eased heartbeat derived from WPM, plus BPM digits.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the pen — 8000 ms cycle (phase-offset +2000 ms): 3000 ms
 *            ease_in_out draw-on, 1500 ms hold (rest discipline), 3000 ms
 *            ease_in un-draw (accelerating erase), 500 ms empty hold.
 *   SUPPORT: pen trail — the last 24 segments behind the tip render as a
 *            Bayer-dithered fade (follow-through), so the stroke settles
 *            instead of ending abruptly.
 *   TEXTURE: right-heart heartbeat — period quantized to 100 ms from
 *            BPM = 50 + 1.5*wpm, shaped as anticipation dip, ease_out
 *            expansion, ease_in_out settle, hold (amplitude scales with
 *            wpm; still at idle).
 *   Anchor:  HEART title and BPM digits hold still (restraint).
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) --- */

/* 4x4 Bayer threshold matrix for 1-bit dithered fades (level 0..16). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Dithered pixel: lit when the Bayer threshold is below `level` (0..16). */
static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    if (BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): mirror of ease_out. */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Ease-in-out (symmetric, slow ends): t in [0,256] -> [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Dithered line: pixels lit via the Bayer level (0..16). */
static void dline(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dpx(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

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
    /* 8000 ms cycle, phase-offset +2000 ms: draw (ease_in_out) 3000 ms,
     * hold full 1500 ms, un-draw (ease_in) 3000 ms, hold empty 500 ms. */
    uint32_t p = (s->now_ms + 2000u) % 8000u;
    int f;
    if (p < 3000u) f = ease_in_out((int)(p * 256u / 3000u));
    else if (p < 4500u) f = 256;
    else if (p < 7500u) f = 256 - ease_in((int)((p - 4500u) * 256u / 3000u));
    else f = 0;
    uint32_t n = 8u + (uint32_t)(f * 172 / 256);   /* 8..180 samples */

    /* solid stroke up to 24 samples behind the tip, then a dithered
     * trail that fades in toward the pen (follow-through) */
    uint32_t solid = n > 24u ? n - 24u : n;
    int px, py;
    heart_pt(0u, 130, &px, &py);
    for (uint32_t i = 1u; i <= solid; i++) {
        int x, y;
        heart_pt(i * 2u, 130, &x, &y);
        kso_line(c, px, py, x, y, true);
        px = x;
        py = y;
    }
    for (uint32_t i = solid + 1u; i <= n; i++) {
        int x, y;
        heart_pt(i * 2u, 130, &x, &y);
        int level = 4 + (int)((i - solid) * 12u / 24u);
        dline(c, px, py, x, y, level);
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

/* Eased heartbeat 94..108 percent over one period: anticipation dip,
 * ease_out expansion, ease_in_out settle, hold. */
static int beat_pct(uint32_t now, uint32_t period) {
    uint32_t ph = now % period;
    uint32_t p1 = period / 4u;
    uint32_t p2 = period / 2u;
    uint32_t p3 = (period * 3u) / 4u;
    if (ph < p1)
        return 100 - (ease_in_out((int)(ph * 256u / p1)) * 6) / 256;
    if (ph < p2)
        return 94 + (ease_out((int)((ph - p1) * 256u / (p2 - p1))) * 14) / 256;
    if (ph < p3)
        return 108 - (ease_in_out((int)((ph - p2) * 256u / (p3 - p2))) * 8) / 256;
    return 100;
}

/* Scratch polygon for the scanline fill; fully rewritten every frame. */
static int16_t hxs[181];
static int16_t hys[181];

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* heartbeat period quantized to 100 ms from BPM = 50 + 1.5*wpm; the
     * eased beat amplitude scales with wpm (still heart at idle) */
    uint32_t bpm = 50u + (uint32_t)s->wpm * 3u / 2u;
    uint32_t period = (60000u / bpm + 50u) / 100u * 100u;
    if (period < 300u) period = 300u;
    int pct = 100 + ((beat_pct(s->now_ms, period) - 100) * (int)s->wpm) / 8;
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
