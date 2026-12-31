// Animation: balanced
/*
 * PoC 33 — "Coffee Break" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left is a steaming cup: cup, handle and saucer are static
 * geometry, the two steam wisps are sine curves driven by now_ms. Right is
 * the break verdict: idle time (now_ms - last_press_ms, wrap-safe) picks
 * TAKE A BREAK (>= 5 s since the last press) or BACK TO IT, shown in a
 * scrolling window, next to the idle seconds, WPM and a little hourglass
 * whose sand runs on now_ms.
 *
 * Left:  cup with handle on a saucer, coffee line, two rising steam wisps.
 * Right: break-status marquee, IDLE seconds, WPM, animated hourglass.
 *
 * Inspired by TurtleAnimations legacy/arc_weave.py (rising woven arcs,
 * re-imagined here as steam wisps) and physics/forces.py (gravity-driven
 * falling sand in the hourglass).
 */
#include "oled_canvas.h"

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

/* Circle outline by column: two points per column, no square roots. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

/* One rising steam wisp: a vertical sine curve above x=sx. */
static void steam(kso_canvas_t *c, uint32_t t, int sx, uint32_t seed) {
    for (int k = 0; k < 12; k++) {
        int x = sx + kso_sin32(t / 160u + (uint32_t)k * 3u + seed) * 3 / 127;
        int y = 70 - k;
        kso_px(c, x, y, true);
        if ((k & 3) == 0) kso_px(c, x + 1, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* saucer */
    kso_hline(c, 12, 102, 40, true);
    kso_hline(c, 18, 100, 28, true);
    /* cup body + coffee surface */
    kso_round_rect(c, 18, 74, 28, 26, 4, true);
    kso_hline(c, 20, 78, 24, true);
    /* handle */
    ring(c, 48, 86, 5, true);
    /* steam */
    steam(c, t, 27, 0u);
    steam(c, t, 37, 11u);

    kso_draw_text_centered(c, 32, 112, "COFFEE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t since = 0xFFFFFFFFu;
    if (s->last_press_ms != 0u) since = t - s->last_press_ms;  /* wrap-safe */
    bool brk = since >= 5000u;
    const char *msg = brk ? "TAKE A BREAK" : "BACK TO IT";

    /* verdict in a narrow window so it always scrolls */
    kso_draw_marquee_centered(c, 12, 40, 8, msg, t, true);

    kso_draw_text(c, 4, 24, "IDLE", true);
    uint32_t sec = since / 1000u;
    draw_u32(c, 40, 24, sec > 999u ? 999u : sec);
    kso_draw_text(c, 4, 36, "WPM", true);
    draw_u32(c, 40, 36, s->wpm);

    /* hourglass: frame is static, one grain falls and the pile grows */
    int cx = 32, top = 84, mid = 101, bot = 118, half = 10;
    kso_hline(c, cx - half, top, 2 * half + 1, true);
    kso_hline(c, cx - half, bot, 2 * half + 1, true);
    kso_line(c, cx - half, top, cx, mid, true);
    kso_line(c, cx + half, top, cx, mid, true);
    kso_line(c, cx, mid, cx - half, bot, true);
    kso_line(c, cx, mid, cx + half, bot, true);
    uint32_t cyc = t / 70u;                          /* sand cycle tick */
    int fall = (int)(cyc % 14u);                     /* 0..13 */
    kso_px(c, cx, top + 2 + fall, true);             /* falling grain */
    int pile = (int)(cyc % 12u);                     /* bottom pile 0..11 */
    for (int j = 0; j < pile; j++) {
        int w = j / 2;
        kso_hline(c, cx - w, bot - 1 - j, 2 * w + 1, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
