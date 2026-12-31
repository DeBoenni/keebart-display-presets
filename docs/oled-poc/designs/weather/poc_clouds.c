// Animation: balanced
/*
 * PoC 88 — "Cloudy Sky" (OLED 64x128, Sofle Choc Pro).
 *
 * Day sky: a pulsing sun and five cumulus blobs (overlapping circles)
 * drifting at different signed speeds, plus birds. Cloud cover follows a
 * slow sine and rises with WPM; rain chance is derived from cover.
 * Balanced mode. Inspired by TurtleAnimations physics/engine.py and
 * physics/particles.py (drifting particle blobs) and legacy/aurora_dots.py
 * (layered drifting shapes over a horizon).
 *
 * Left:  the sky itself — sun with pulsing rays, five drifting cumulus
 *        clouds, two birds, horizon with hills.
 * Right: cloud-cover % in big digits plus a bar, rain chance with animated
 *        drops in a frame, a bobbing cloud icon, CLEAR/CLOUDY/STORMY verdict.
 */
#include "oled_canvas.h"

static uint32_t hash32(uint32_t n) {
    n ^= n >> 16; n *= 0x7feb352du; n ^= n >> 15; n *= 0x846ca68bu; n ^= n >> 16;
    return n;
}

static int scroll_off(uint32_t now_ms, int spd) {
    int mag = spd < 0 ? -spd : spd;
    uint32_t off = (now_ms / 1000u) * (uint32_t)mag + ((now_ms % 1000u) * (uint32_t)mag) / 1000u;
    return spd < 0 ? -(int)off : (int)off;
}

/* Wrap a drifting x position into [-34, 64) over a span of 98 px. */
static int wrap_x(uint32_t now_ms, int spd, int seed) {
    int off = scroll_off(now_ms, spd) + seed;
    int span = 98;
    int m = off % span;
    if (m < 0) m += span;
    return m - 34;
}

/* Cumulus blob centred at (cx, cy), scale s = 0..2. */
static void cloud(kso_canvas_t *c, int cx, int cy, int s) {
    kso_fill_circle(c, cx - 6 - s, cy + 2, 4 + s, true);
    kso_fill_circle(c, cx, cy, 5 + s, true);
    kso_fill_circle(c, cx + 6 + s, cy + 2, 4 + s, true);
    kso_fill_rect(c, cx - 8 - s, cy + 2, 17 + 2 * s, 4 + s, true);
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* sun with pulsing rays */
    int pulse = (kso_sin32(now / 120u) + 127) / 64;      /* 0..3 */
    kso_fill_circle(c, 13, 15, 6, true);
    for (int k = 0; k < 8; k++) {
        int csn = kso_sin32((uint32_t)(k * 4 + 8));
        int sn = kso_sin32((uint32_t)(k * 4));
        kso_line(c, 13 + 8 * csn / 127, 15 + 8 * sn / 127,
                    13 + (10 + pulse) * csn / 127, 15 + (10 + pulse) * sn / 127, true);
    }

    /* drifting cumulus clouds */
    for (int j = 0; j < 5; j++) {
        uint32_t h = hash32((uint32_t)j * 77u + 0xc10u);
        int spd = 6 + (int)(h % 9u);
        if ((h & 64u) != 0u) spd = -spd;
        int x = wrap_x(now, spd, (int)((h >> 8) & 31u));
        int y = 32 + j * 15 + (int)((h >> 13) & 3u);
        cloud(c, x, y, (int)((h >> 16) % 3u));
    }

    /* birds */
    for (int b = 0; b < 2; b++) {
        int bx = wrap_x(now, 5 + b * 2, b * 30 + 10);
        int by = 24 + b * 7 + kso_sin32(now / 300u + (uint32_t)b * 8u) / 40;
        kso_px(c, bx, by, true);
        kso_px(c, bx + 2, by, true);
        kso_px(c, bx + 1, by - 1, true);
    }

    /* horizon + hills */
    kso_hline(c, 0, 118, 64, true);
    kso_line(c, 6, 118, 18, 110, true);
    kso_line(c, 18, 110, 30, 118, true);
    kso_draw_text(c, 2, 2, "SKY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int base = 40 + kso_sin32(now / 1500u) * 30 / 127;    /* 10..70 */
    int cover = base + (int)s->wpm / 4;
    if (cover < 5) cover = 5;
    if (cover > 95) cover = 95;
    int rain = 0;
    if (cover > 55) {
        rain = (cover - 55) * 3;
        if (rain > 99) rain = 99;
    }

    kso_draw_text(c, 2, 4, "SKY", true);
    int bob = kso_sin32(now / 260u) / 40;
    cloud(c, 48, 9 + bob, 0);

    char pct[5];
    pct[0] = (char)('0' + cover / 10);
    pct[1] = (char)('0' + cover % 10);
    pct[2] = '%';
    pct[3] = '\0';
    draw_big2(c, 30, 20, pct);

    kso_draw_text(c, 2, 40, "COVER", true);
    kso_rect(c, 2, 50, 60, 8, true);
    kso_fill_rect(c, 3, 51, 58 * cover / 100, 6, true);

    kso_draw_text(c, 2, 64, "RAIN", true);
    char rp[5];
    rp[0] = (char)('0' + rain / 10);
    rp[1] = (char)('0' + rain % 10);
    rp[2] = '%';
    rp[3] = '\0';
    kso_draw_text(c, 30, 64, rp, true);

    /* animated rain drops in a frame */
    kso_rect(c, 2, 78, 60, 30, true);
    for (int i = 0; i < 10; i++) {
        uint32_t h = hash32((uint32_t)i * 7u + 1u);
        int x = 5 + (int)(h % 54u);
        int sp = 1 + (int)((h >> 8) & 3u);
        int y = 80 + (int)(((now / 60u) * (uint32_t)sp + (uint32_t)i * 17u) % 26u);
        kso_px(c, x, y, true);
        kso_px(c, x, y + 1, true);
    }

    kso_draw_text_centered(c, 32, 114, cover > 70 ? "STORMY" : (cover > 40 ? "CLOUDY" : "CLEAR"), true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
