// Animation: balanced
/*
 * PoC 35 — "Blooming Flower" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, throttles when idle. The bloom stage is
 * a pure function of the session press total (left+right presses), the drift
 * of the falling petals a pure function of now_ms, so every frame depends only
 * on the state snapshot. WPM only changes how fast the petals fall.
 *
 * Left:  a flower whose petals open as keypresses add up (tight bud at 0
 *        presses, fully open at 96+), stem, two leaves, grass, bloom percent.
 * Right: petals falling on a sine drift over a waving grass line, WPM readout.
 */
#include "oled_canvas.h"

#define BLOOM_MAX 96
#define PETALS 8
#define DRIFT_PETALS 10

/* Bloom stage 0..BLOOM_MAX from total keypresses. */
static int bloom_of(const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    if (total > (uint32_t)BLOOM_MAX) total = (uint32_t)BLOOM_MAX;
    return (int)total;
}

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

/* Filled triangle, scanline; edges with dy==0 never divide. */
static void fill_tri(kso_canvas_t *c, int ax, int ay, int bx, int by,
                     int cx, int cy, bool on) {
    int ymin = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    int ymax = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    for (int y = ymin; y <= ymax; y++) {
        int xs[3];
        int n = 0;
        if ((y >= ay && y < by) || (y >= by && y < ay))
            xs[n++] = ax + (bx - ax) * (y - ay) / (by - ay);
        if ((y >= by && y < cy) || (y >= cy && y < by))
            xs[n++] = bx + (cx - bx) * (y - by) / (cy - by);
        if ((y >= cy && y < ay) || (y >= ay && y < cy))
            xs[n++] = cx + (ax - cx) * (y - cy) / (ay - cy);
        if (n >= 2) {
            int x0 = xs[0] < xs[1] ? xs[0] : xs[1];
            int x1 = xs[0] < xs[1] ? xs[1] : xs[0];
            kso_hline(c, x0, y, x1 - x0 + 1, on);
        }
    }
}

/* Petal: a line of growing/shrinking discs along direction phase p. */
static void petal(kso_canvas_t *c, int cx, int cy, uint32_t p, int len) {
    int dx = kso_sin32(p + 8u);            /* cos */
    int dy = kso_sin32(p);                 /* sin, negative = up */
    for (int k = 1; k <= len; k++) {
        int x = cx + (dx * k) / 127;
        int y = cy + (dy * k) / 127;
        int w = k < len - k ? k : len - k; /* widest mid-petal */
        if (w > 3) w = 3;
        if (w < 1) w = 1;
        kso_fill_circle(c, x, y, w, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int bloom = bloom_of(s);
    int cx = 30, cy = 58;

    kso_draw_text_centered(c, 32, 2, "SPRING", true);

    /* sun with slowly blinking rays */
    kso_fill_circle(c, 54, 12, 3, true);
    if (((s->now_ms / 700u) & 1u) == 0u) {
        for (int a = 0; a < 8; a++) {
            int dx = (kso_sin32((uint32_t)a * 4u) * 6) / 127;
            int dy = (kso_sin32((uint32_t)a * 4u + 8u) * 6) / 127;
            kso_px(c, 54 + dx, 12 + dy, true);
        }
    }

    /* drifting pollen motes in the breeze */
    for (int i = 0; i < 5; i++) {
        uint32_t n = (uint32_t)i * 2246822519u + 4242u;
        int px = (int)((s->now_ms / 90u + (n & 0x3Fu)) % 64u);
        int py = 16 + (int)((n >> 6) % 24u) +
                 (kso_sin32(s->now_ms / 380u + (uint32_t)i * 13u) * 2) / 127;
        kso_px(c, px, py, true);
    }

    /* petals: closed bud points up, full bloom spreads radially */
    for (int i = 0; i < PETALS; i++) {
        int p = 24 + ((2 * i - 7) * bloom) / 48;   /* 24 = up, spreads to +-14 */
        int len = 4 + (bloom * 12) / BLOOM_MAX;    /* 4..16 */
        petal(c, cx, cy, (uint32_t)p, len);
    }
    kso_fill_circle(c, cx, cy, 2 + bloom / 32, true);

    /* stem, leaves, ground, grass */
    kso_vline(c, cx, cy + 3, 110 - (cy + 3), true);
    fill_tri(c, cx, 92, cx - 9, 88, cx - 9, 95, true);
    fill_tri(c, cx, 101, cx + 9, 97, cx + 9, 104, true);
    kso_hline(c, 0, 110, 64, true);
    for (int x = 2; x < 64; x += 6) kso_vline(c, x, 107, 3, true);

    /* bloom progress from presses */
    kso_draw_text(c, 2, 118, "BLOOM", true);
    draw_u32(c, 34, 118, (uint32_t)((bloom * 100) / BLOOM_MAX));
    kso_draw_text(c, 54, 118, "%", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t tick = s->now_ms / 45u;
    int speed = 1 + (int)s->wpm / 30;            /* 1..9, wpm = speed only */
    int span = 118;

    kso_draw_text(c, 2, 2, "WPM", true);
    draw_u32(c, 26, 2, s->wpm);

    /* falling petals on a sine drift */
    for (int i = 0; i < DRIFT_PETALS; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 12345u;
        int x0 = 4 + (int)((n >> 11) % 56u);
        int rise = 1 + (int)((n >> 8) & 3u);
        uint32_t fall = ((tick % (uint32_t)span) * (uint32_t)(speed * rise) +
                         (n & 0x7Fu) * 13u) % (uint32_t)span;
        int y = 116 - (int)fall;
        int sway = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 7u) * 3) / 127;
        kso_fill_circle(c, x0 + sway, y, 1, true);
    }

    /* waving grass line */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int g = 116 + (kso_sin32(s->now_ms / 420u + (uint32_t)x * 3u) * 2) / 127;
        kso_px(c, x, g, true);
    }
    kso_hline(c, 0, 120, 64, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
