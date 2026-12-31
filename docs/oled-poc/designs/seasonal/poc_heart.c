// Animation: balanced
/*
 * PoC 210 — "Valentine Heart" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: every pixel derives from now_ms; the heartbeat rate is
 * BPM = 45 + wpm, so the scene beats slowly while idle and races while
 * typing. No persistent state, no heap, integer math only. Distinct from
 * poc_valentine.c (fixed-rate heart + ECG traces) and poc_hearts.c
 * (free-floating heart sprites): here the beat rate itself follows wpm,
 * the heart is wedge-built with a cleared notch, and the right half is
 * an arrow-pierced pair with a segmented BEATS bar.
 *
 * Left:  big scanline heart pulsing on the beat, small hearts rising
 *        along the side rails, layer marquee up top, BPM tag below.
 * Right: two overlapping hearts pierced by a fletched arrow, a 2x LOVE
 *        wordmark, 8 micro hearts drifting on sine paths, and a BEATS
 *        bar that fills with wpm.
 */
#include "oled_canvas.h"

/* Heart sprites, row-major MSB-first 1bpp. */
static const uint8_t HEART5[4] = {0x50, 0xF8, 0x70, 0x20};             /* 5x4 */
static const uint8_t HEART7[6] = {0x6C, 0xFE, 0xFE, 0x7C, 0x38, 0x10}; /* 7x6 */

/* Beat: BPM = 45 + wpm; each beat splits into quarters mapped to the
   pulse scale steps 100 / 108 / 100 / 94 percent. */
static int beat_pct(const kso_state_t *s) {
    uint32_t period = 60000u / (45u + (uint32_t)s->wpm);
    uint32_t phase = s->now_ms % period;
    static const int8_t PCT[4] = {100, 108, 100, 94};
    return PCT[(phase * 4u) / period];
}

/* Per-index pseudo-random byte, stable across frames. */
static uint8_t hseed(int i) {
    uint32_t n = (uint32_t)i * 2654435761u + 131u;
    return (uint8_t)(n >> 24);
}

/* Largest dx with dx*dx + dy*dy <= r*r. */
static int span_dx(int r, int dy) {
    int dx = r;
    while (dx > 0 && dx * dx + dy * dy > r * r) dx--;
    return dx;
}

/* Filled heart: two lobe discs plus a taper wedge meeting at the bottom
   tip, filled by scanline spans, with a small cleared notch between the
   lobes. (cx,cy) is the visual center, r the lobe radius, pct the pulse
   scale in percent (rounded to pixel offsets). */
static void heart(kso_canvas_t *c, int cx, int cy, int r, int pct, bool on) {
    int sep = ((r - 1) * pct + 50) / 100;     /* lobe offset from cx */
    int rr = (r * pct + 50) / 100;            /* scaled lobe radius */
    int ly = cy - sep;                        /* lobe center line */
    int tip = cy + ((2 * r + 2) * pct + 50) / 100;
    int lx = cx - sep, rx = cx + sep;
    for (int y = ly - rr; y <= tip; y++) {
        int dy = y - ly;
        if (dy >= -rr && dy <= rr) {          /* lobe spans */
            int dx = span_dx(rr, dy);
            kso_hline(c, lx - dx, y, 2 * dx + 1, on);
            kso_hline(c, rx - dx, y, 2 * dx + 1, on);
        }
        if (y >= ly && tip > ly) {            /* wedge span */
            int t = y - ly, span = tip - ly;
            int wl = (lx - rr) + (cx - lx + rr) * t / span;
            int wr = (rx + rr) + (cx - rx - rr) * t / span;
            kso_hline(c, wl, y, wr - wl + 1, on);
        }
    }
    kso_line(c, lx - rr, ly, cx, tip, on);    /* taper outlines */
    kso_line(c, rx + rr, ly, cx, tip, on);
    kso_fill_rect(c, cx - 1, ly - rr + 5, 3, 4, !on); /* top notch */
}

/* Solid triangle via integer edge-function test. */
static void fill_tri(kso_canvas_t *c, int x0, int y0, int x1, int y1,
                     int x2, int y2, bool on) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            int e1 = (x1 - x0) * (y - y0) - (y1 - y0) * (x - x0);
            int e2 = (x2 - x1) * (y - y1) - (y2 - y1) * (x - x1);
            int e3 = (x0 - x2) * (y - y2) - (y0 - y2) * (x - x2);
            if ((e1 >= 0 && e2 >= 0 && e3 >= 0) ||
                (e1 <= 0 && e2 <= 0 && e3 <= 0)) {
                kso_px(c, x, y, on);
            }
        }
    }
}

/* Cupid arrow: carved shaft through the hearts, triangle head,
   fletching ticks at the tail. */
static void arrow(kso_canvas_t *c) {
    kso_line(c, 3, 51, 59, 7, false);         /* carve flanks */
    kso_line(c, 1, 49, 57, 5, false);
    kso_line(c, 2, 50, 58, 6, true);          /* shaft */
    fill_tri(c, 58, 6, 56, 11, 52, 7, true);  /* head */
    for (int k = 0; k < 3; k++) {             /* fletching */
        int bx = 2 + 3 * k, by = 50 - 2 * k;
        kso_line(c, bx - 2, by - 3, bx + 2, by + 3, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* small hearts rising along the side rails */
    uint32_t t = (s->now_ms / 30u) % 134u;
    for (int i = 0; i < 6; i++) {
        uint8_t sd = hseed(i);
        int x = ((i & 1) ? 54 : 2) + (int)(sd % ((i & 1) ? 2u : 3u));
        x += (kso_sin32(s->now_ms / 400u + (uint32_t)i * 11u) * 2) / 127;
        int y = (int)(((uint32_t)sd * 7u + 134u - t) % 134u) - 6;
        kso_blit_mask(c, x, y, 7, 6, HEART7, true);
    }

    /* the big beating heart */
    heart(c, 32, 58, 9, beat_pct(s), true);

    /* keypress flutter: fresh presses pop two micro hearts */
    if (s->now_ms - s->last_press_ms < 600u) {
        kso_blit_mask(c, 12, 41, 5, 4, HEART5, true);
        kso_blit_mask(c, 51, 45, 5, 4, HEART5, true);
    }

    /* layer name marquee, kept clear of the rails */
    kso_draw_marquee_centered(c, 13, 39, 2,
                              s->layer_name[0] ? s->layer_name : "BASE",
                              s->now_ms, true);

    /* beat-rate tag: BPM = 45 + wpm */
    kso_draw_text(c, 14, 120, "BPM", true);
    uint32_t bpm = 45u + s->wpm;
    char n[4] = {
        (char)('0' + (bpm / 100u) % 10u),
        (char)('0' + (bpm / 10u) % 10u),
        (char)('0' + bpm % 10u),
        '\0'
    };
    kso_draw_text(c, 33, 120, n, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int pct = beat_pct(s);
    int grow = pct >= 108 ? 1 : (pct <= 94 ? -1 : 0);

    /* two overlapping hearts beating together */
    heart(c, 25, 22, 6 + grow, 100, true);
    heart(c, 39, 26, 6 + grow, 100, true);
    arrow(c);

    /* LOVE wordmark, 2x font scale */
    const char *msg = "LOVE";
    int x0 = 32 - kso_text_width(msg);
    for (int i = 0; msg[i]; i++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)msg[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 12 + col * 2, 54 + row * 2,
                                  2, 2, true);
                }
            }
        }
    }

    /* 8 micro hearts drifting on sine paths */
    for (int i = 0; i < 8; i++) {
        uint8_t sd = hseed(i + 40);
        int x = 6 + (int)(sd % 42u) +
                (kso_sin32(s->now_ms / 700u + (uint32_t)i * 4u) * 6) / 127;
        uint32_t t = (s->now_ms / 55u) % 35u;
        int y = 70 + (int)(((uint32_t)sd * 5u + 35u - t) % 35u);
        kso_blit_mask(c, x, y, 5, 4, HEART5, true);
    }

    /* BEATS readout: label, wpm digits, beat pip, segmented bar */
    kso_draw_text(c, 2, 111, "BEATS", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 34, 111, n, true);
    if (grow > 0) kso_blit_mask(c, 54, 112, 5, 4, HEART5, true);

    uint32_t lit = ((uint32_t)s->wpm * 12u + 119u) / 120u;
    if (lit > 12u) lit = 12u;
    for (int k = 0; k < 12; k++) {
        kso_fill_rect(c, 3 + k * 5, 120, 4, 5, k < (int)lit);
    }
    kso_hline(c, 3, 126, 56, true); /* track under the segments */
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
