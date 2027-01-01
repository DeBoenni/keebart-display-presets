// Animation: balanced
/*
 * PoC 210 — "Valentine Heart" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: every pixel derives from now_ms; the heartbeat rate is
 * BPM = 45 + wpm (period quantized to 100 ms), so the scene beats slowly
 * while idle and races while typing. No persistent state, no heap,
 * integer math only. Distinct from poc_valentine.c (fixed-rate heart +
 * ECG traces) and poc_hearts.c (free-floating heart sprites): here the
 * beat rate itself follows wpm, the heart is wedge-built with a cleared
 * notch, and the right half is an arrow-pierced pair with a segmented
 * BEATS bar.
 *
 * Left:  big scanline heart pulsing on the beat, small hearts rising
 *        along the side rails, layer marquee up top, BPM tag below.
 * Right: two overlapping hearts pierced by a fletched arrow, a 2x LOVE
 *        wordmark, 8 micro hearts drifting on sine paths, and a BEATS
 *        bar that fills with wpm.
 *
 * Motion: decelerate family (ease_out/ease_in/ease_in_out on kso_sin32 per
 *   MOTION_SPEC.md); every duration is a multiple of 100 ms.
 *   HERO:    the heartbeat — each beat period is shaped as a 25% ease_in_out
 *            anticipation dip (100->94%), a 25% ease_out expansion
 *            (94->108%), a 25% ease_in_out settle (108->100%) and a 25%
 *            hold, replacing the old 4-step table.
 *   SUPPORT: keypress flutter — micro hearts stay hidden for 100 ms
 *            (anticipation), pop up 2px on ease_out, then fade out on an
 *            ease_in dithered ramp (follow-through); rising rail hearts
 *            dissolve at the top via Bayer dither instead of popping.
 *   TEXTURE: micro hearts drift on sine arcs with 100 ms phase stagger
 *            (cap 400 ms) and Bayer-dithered wrap fades.
 *   Anchor:  arrow, LOVE wordmark, BEATS bar and BPM digits hold still
 *            (telemetry restraint).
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

/* Dithered sprite blit: mask pixels lit via the Bayer level (0..16). */
static void blit_dither(kso_canvas_t *c, int x, int y, int w, int h,
                        const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7)))
                dpx(c, x + i, y + j, level);
        }
    }
}

/* Heart sprites, row-major MSB-first 1bpp. */
static const uint8_t HEART5[4] = {0x50, 0xF8, 0x70, 0x20};             /* 5x4 */
static const uint8_t HEART7[6] = {0x6C, 0xFE, 0xFE, 0x7C, 0x38, 0x10}; /* 7x6 */

/* Beat period in ms, quantized to 100 ms: BPM = 45 + wpm. */
static uint32_t beat_period(const kso_state_t *s) {
    uint32_t bpm = 45u + (uint32_t)s->wpm;
    uint32_t period = (60000u / bpm + 50u) / 100u * 100u;
    if (period < 300u) period = 300u;
    return period;
}

/* Eased heartbeat scale percent over one period: anticipation dip
 * (100->94), ease_out expansion (94->108), ease_in_out settle (108->100),
 * then a hold at 100 for the final quarter. */
static int beat_scale(uint32_t now, uint32_t period) {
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
    uint32_t period = beat_period(s);

    /* small hearts rising along the side rails; each dissolves into the
     * top edge on a Bayer dither instead of popping at the wrap */
    for (int i = 0; i < 6; i++) {
        uint8_t sd = hseed(i);
        uint32_t dur = 4000u + (uint32_t)(sd % 5u) * 500u;   /* 4000..6000 ms */
        uint32_t ph = (s->now_ms + (uint32_t)sd * 7u) % dur;
        int prog = (int)(ph * 256u / dur);
        int y = 128 - (prog * 134) / 256;                    /* 128..-6 */
        int x = ((i & 1) ? 54 : 2) + (int)(sd % ((i & 1) ? 2u : 3u));
        x += (kso_sin32((s->now_ms + (uint32_t)(i % 5) * 100u) / 400u +
                        (uint32_t)i * 11u) * 2) / 127;
        int level = 16;
        if (y < 20) level = (y + 6) * 16 / 26;
        if (level < 0) level = 0;
        blit_dither(c, x, y, 7, 6, HEART7, level);
    }

    /* the big beating heart (hero) */
    heart(c, 32, 58, 9, beat_scale(s->now_ms, period), true);

    /* keypress flutter: hidden 100 ms (anticipation), pop up on ease_out,
     * then settle on an ease_in dithered fade (follow-through) */
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age >= 100u && age < 500u) {
        int dy, level;
        if (age < 300u) {
            int p = ease_out((int)((age - 100u) * 256u / 200u));
            dy = 2 - (p * 2) / 256;
            level = 16;
        } else {
            dy = 0;
            level = 16 - (ease_in((int)((age - 300u) * 256u / 200u)) * 16) / 256;
        }
        blit_dither(c, 12, 41 + dy, 5, 4, HEART5, level);
        blit_dither(c, 51, 45 + dy, 5, 4, HEART5, level);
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
    int pct = beat_scale(s->now_ms, beat_period(s));

    /* two overlapping hearts beating together on the eased curve */
    heart(c, 25, 22, 6, pct, true);
    heart(c, 39, 26, 6, pct, true);
    arrow(c);

    /* LOVE wordmark, 2x font scale (static anchor) */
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

    /* 8 micro hearts drifting on sine arcs, 100 ms phase stagger (cap
     * 400 ms), Bayer-dithered fades at both ends of their band */
    for (int i = 0; i < 8; i++) {
        uint8_t sd = hseed(i + 40);
        uint32_t dur = 3000u + (uint32_t)(sd % 4u) * 500u;
        uint32_t ph = (s->now_ms + (uint32_t)sd * 5u) % dur;
        int prog = (int)(ph * 256u / dur);
        int y = 105 - (prog * 35) / 256;                 /* 105..70 */
        int x = 6 + (int)(sd % 42u) +
                (kso_sin32((s->now_ms + (uint32_t)(i % 5) * 100u) / 700u +
                           (uint32_t)i * 4u) * 6) / 127;
        int level = 16;
        if (y > 100) level = (105 - y) * 16 / 5;
        else if (y < 75) level = (y - 70) * 16 / 5;
        if (level > 16) level = 16;
        if (level < 0) level = 0;
        blit_dither(c, x, y, 5, 4, HEART5, level);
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
    if (pct > 104) kso_blit_mask(c, 54, 112, 5, 4, HEART5, true);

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
