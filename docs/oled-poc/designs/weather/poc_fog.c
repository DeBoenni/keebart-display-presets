// Animation: balanced
/*
 * PoC 86 — "Fog Bank" (OLED 64x128, Sofle Choc Pro).
 *
 * Drifting fog over a moonlit horizon: five horizontal dithered bands
 * (checkerboard density 1..4 quarters) scroll at different signed speeds;
 * 8x8 hash cells are punched out so the fog reads as blobs, not a grid.
 * Balanced mode: redraws while active, throttles when idle.
 * Inspired by TurtleAnimations legacy/aurora_dots.py (density-graded dot
 * curtains drifting across a night sky).
 *
 * Left:  moon with craters, twinkling stars, five scrolling fog bands,
 *        horizon line and pine silhouettes, FOG label.
 * Right: visibility % (gusts and typing stir the fog), a wind arrow whose
 *        direction flips in hash-of-time buckets, a live fog strip, gust value.
 */
#include "oled_canvas.h"

#define FOG_BANDS 5

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

/* Signed scroll offset (px) for speed spd px/s without 32-bit overflow. */
static int scroll_off(uint32_t now_ms, int spd) {
    int mag = spd < 0 ? -spd : spd;
    uint32_t off = (now_ms / 1000u) * (uint32_t)mag + ((now_ms % 1000u) * (uint32_t)mag) / 1000u;
    return spd < 0 ? -(int)off : (int)off;
}

static int band_spd(int i) {
    int m = 4 + (int)(hash32((uint32_t)i ^ 0x5f11u) % 9u);   /* 4..12 px/s */
    return (hash32((uint32_t)i ^ 0xab3u) & 1u) ? m : -m;
}

static int band_dens(int i) {
    int d = 1 + (int)(hash32((uint32_t)i ^ 0xd5e7u) % 3u);    /* 1..3 */
    if (i >= 3) d += 1;                                       /* thicker near ground, max 4 */
    return d;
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

/* 5x7 font scaled 2x, centred on cx. */
static void draw_big2(kso_canvas_t *c, int cx, int y, const char *txt) {
    int n = 0;
    while (txt[n]) n++;
    int total = n * 12 - 2;
    int x0 = cx - total / 2;
    for (int i = 0; i < n; i++) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)txt[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (g[col] & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x0 + i * 12 + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

static void fog_band(kso_canvas_t *c, uint32_t now_ms, int i, int y0, int h) {
    int d = band_dens(i);
    int off = scroll_off(now_ms, band_spd(i));
    uint32_t cell_t = now_ms / 2400u;
    for (int y = y0; y < y0 + h && y < 112; y++) {
        for (int x = 0; x < 64; x++) {
            uint32_t cell = hash32((uint32_t)(x >> 3) + (uint32_t)(y >> 3) * 8u +
                                   (uint32_t)i * 131u + cell_t * 7u);
            if ((cell & 3u) == 3u) continue;   /* hole in the fog */
            if ((((unsigned)(x + off) ^ (unsigned)y) & 3u) < (unsigned)d)
                kso_px(c, x, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t tw = now / 200u;

    /* twinkling stars */
    for (int i = 0; i < 16; i++) {
        int x = (int)(hash32((uint32_t)i * 3u + 11u) & 63u);
        int y = 4 + (int)(hash32((uint32_t)i * 5u + 7u) % 56u);
        if ((hash32((uint32_t)i * 17u + tw) & 3u) == 3u) continue;
        kso_px(c, x, y, true);
        if ((hash32((uint32_t)i + 99u) & 7u) == 0u) {
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y + 1, true);
        }
    }

    /* moon with craters */
    kso_fill_circle(c, 46, 22, 9, true);
    kso_px(c, 43, 20, false); kso_px(c, 44, 20, false); kso_px(c, 43, 21, false);
    kso_px(c, 49, 25, false); kso_px(c, 50, 25, false); kso_px(c, 49, 26, false);
    kso_px(c, 47, 18, false); kso_px(c, 48, 18, false);

    /* fog bands drifting over moon and sky */
    for (int i = 0; i < FOG_BANDS; i++) {
        fog_band(c, now, i, 28 + i * 14, 9 + (int)(hash32((uint32_t)i ^ 0xbeefu) % 5u));
    }

    /* horizon + pine silhouettes */
    kso_hline(c, 0, 112, 64, true);
    for (int t = 0; t < 3; t++) {
        int tx = 6 + (int)(hash32((uint32_t)t * 41u + 3u) % 52u);
        int th = 8 + (int)(hash32((uint32_t)t * 13u + 5u) % 6u);
        kso_vline(c, tx, 112 - th, th, true);
        for (int k = 0; k < th; k += 2) {
            int w = (th - k) / 2;
            kso_hline(c, tx - w, 112 - th + k, 2 * w + 1, true);
        }
    }
    kso_draw_text(c, 2, 2, "FOG", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int gust = kso_sin32(now / 220u);                    /* -127..127 */
    int vis = 72 + gust / 5 - (int)s->wpm / 6;            /* typing stirs the fog */
    if (vis < 5) vis = 5;
    if (vis > 99) vis = 99;

    char pct[5];
    pct[0] = (char)('0' + vis / 10);
    pct[1] = (char)('0' + vis % 10);
    pct[2] = '%';
    pct[3] = '\0';

    kso_draw_text_centered(c, 32, 4, "FOG VIS", true);
    draw_big2(c, 32, 18, pct);
    kso_draw_text_centered(c, 32, 38, "VISIBLE", true);

    /* wind arrow: direction flips in 5 s hash buckets, length = wpm + gust */
    uint32_t bucket = now / 5000u;
    int dir = (hash32(bucket ^ 0x77u) & 1u) ? 1 : -1;
    int ag = gust < 0 ? -gust : gust;
    int len = 10 + (int)s->wpm / 5 + ag / 12;
    if (len > 26) len = 26;
    int y = 58;
    int x0 = 32 - dir * (len / 2);
    int x1 = 32 + dir * (len / 2);
    kso_line(c, x0, y, x1, y, true);
    kso_line(c, x1, y, x1 - dir * 5, y - 3, true);
    kso_line(c, x1, y, x1 - dir * 5, y + 3, true);
    kso_draw_text_centered(c, 32, 68, dir > 0 ? "WIND >E" : "WIND <W", true);

    /* live fog strip scrolling at fixed speed */
    int off = scroll_off(now, 7);
    for (int y2 = 92; y2 < 104; y2++) {
        for (int x = 0; x < 64; x++) {
            if ((((unsigned)(x + off) ^ (unsigned)y2) & 3u) < 2u) kso_px(c, x, y2, true);
        }
    }

    kso_draw_text(c, 2, 114, "GUST", true);
    draw_u32(c, 36, 114, (uint32_t)ag / 2u);
    kso_draw_text(c, 2, 124, s->last_key[0] ? s->last_key : "-", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
