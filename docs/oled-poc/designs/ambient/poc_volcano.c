// Animation: always
/*
 * PoC 206 — "Volcano" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-on eruption scene. Left: mountain silhouette with a glowing crater,
 * a flickering lava channel down the slope, and smoke puffs rising. Right:
 * an eruption column of ballistic particles (integer parabolas) above a
 * small cone, plus slow ash rain. A press within 1.2 s triggers an eruption
 * burst; wpm = plume height.
 *
 * Left:  big mountain silhouette, flickering crater glow, lava channel,
 *        rising smoke rings, ground, WPM readout.
 * Right: small cone + ballistic eruption column, press-triggered burst
 *        shower, slow ash rain, WPM readout.
 */
#include "oled_canvas.h"

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Thin ring (smoke puff). */
static void ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Eruption burst strength 0..7 from press recency (wrap-safe). */
static int burst_of(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return 0;
    if (s->now_ms < s->last_press_ms) return 0;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (since >= 1200u) return 0;
    return (int)((1200u - since) / 150u);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "VOLCANO", true);
    /* mountain silhouette, apex (32,30), base y=96 */
    for (int y = 30; y <= 96; y++) {
        int hw = (y - 30) * 30 / 66;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, true);
    }
    /* crater: flatten the top, glowing lava pool that flickers */
    kso_fill_rect(c, 26, 29, 12, 5, false);
    int fr = kso_sin32(s->now_ms / 90u) >= 64 ? 4 : 3;
    kso_fill_circle(c, 32, 31, fr, true);
    /* flickering lava channel down the right slope */
    for (int y = 36; y <= 92; y += 2) {
        if (((s->now_ms / 90u + (uint32_t)y) % 3u) == 0u) continue;
        int x = 32 + (y - 36) / 3
              + (kso_sin32(s->now_ms / 80u + (uint32_t)y * 3u) * 2) / 127;
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
    }
    /* smoke puffs rising from the crater */
    for (int i = 0; i < 3; i++) {
        uint32_t age = (s->now_ms / 650u + (uint32_t)i * 217u) % 650u;
        int sy = 28 - (int)(age * 18u / 650u);
        int sr = 2 + (int)(age / 220u);
        int sx = 32 + (kso_sin32(s->now_ms / 500u + (uint32_t)i * 9u) * 3) / 127;
        if (sy > 8) ring(c, sx, sy, sr);
    }
    /* ground + sparse grass */
    kso_hline(c, 0, 97, 64, true);
    for (int i = 0; i < 4; i++) {
        int gx = 6 + i * 16;
        kso_vline(c, gx, 98, 2 + (i % 2) * 2, true);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "W", true);
    draw_u32(c, 10, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int wpm = (int)s->wpm;
    int burst = burst_of(s);
    kso_draw_text_centered(c, 32, 2, "ERUPTION", true);
    /* small cone, apex (32,84), base y=112 */
    for (int y = 84; y <= 112; y++) {
        int hw = (y - 84) * 18 / 28;
        kso_hline(c, 32 - hw, y, 2 * hw + 1, true);
    }
    kso_fill_rect(c, 28, 83, 8, 3, false);
    kso_fill_circle(c, 32, 84, 3, true);
    /* ballistic eruption column: integer parabolas, height scales with wpm */
    for (int i = 0; i < 16; i++) {
        uint32_t n = (uint32_t)i * 748796421u + 31u;
        int vx = (int)(n % 21u) - 10;                            /* -10..10 */
        int vy = 18 + (int)((n >> 8) % (uint32_t)(12 + wpm / 3)) + burst * 5;
        int T = 60 + (int)((n >> 16) % 60u);                    /* 60..119 */
        int t = (int)((s->now_ms / 12u + (uint32_t)i * (uint32_t)(T / 16 + 1)) % (uint32_t)T);
        int x = 32 + vx * t / 40;
        int y = 84 - vy * t / 40 + (t * t) / 240;
        kso_px(c, x, y, true);
    }
    /* press burst: extra wide shower */
    if (burst > 0) {
        for (int j = 0; j < 8; j++) {
            int t2 = (int)((s->now_ms / 10u + (uint32_t)j * 13u) % 70u);
            int x = 32 + ((j * 37) % 25 - 12) * t2 / 30;
            int y = 84 - (36 + burst * 4) * t2 / 40 + (t2 * t2) / 200;
            kso_px(c, x, y, true);
        }
    }
    /* slow ash rain */
    for (int i = 0; i < 12; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 7u;
        int x = (int)((n >> 24) % 64u);
        int y = (int)((s->now_ms / 140u + (uint32_t)i * 53u) % 128u);
        kso_px(c, x, y, true);
    }
    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, burst > 0 ? "BOOM" : "ASH", true);
    kso_draw_text(c, 40, 120, "W", true);
    draw_u32(c, 48, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
