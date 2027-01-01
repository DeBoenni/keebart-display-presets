// Animation: balanced
/*
 * PoC 88 — "Cloudy Sky" (OLED 64x128, Sofle Choc Pro).
 *
 * Day sky: a breathing sun and five cumulus blobs (overlapping circles)
 * drifting at different signed speeds, plus birds. Cloud cover follows a
 * slow sine and rises with WPM; rain chance is derived from cover.
 * Balanced mode. Inspired by TurtleAnimations physics/engine.py and
 * physics/particles.py (drifting particle blobs) and legacy/aurora_dots.py
 * (layered drifting shapes over a horizon).
 *
 * Left:  the sky itself — sun with eased breathing rays, five drifting
 *        cumulus clouds, two birds, horizon with hills.
 * Right: cloud-cover % in big digits plus an eased bar, rain chance with
 *        animated drops in a frame, a bobbing cloud icon, CLEAR/CLOUDY/
 *        STORMY verdict.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_out for the sun's bloom and the cover-bar glide, ease_in
 *   for raindrop gravity, ease_in_out for the sun's settle. Cloud/bird
 *   drift stays linear (continuous loops per spec). Every transition
 *   duration is a multiple of 100 ms; motion is computed per frame.
 *   Layers: HERO = the sun on a 4000 ms breathe cycle (anticipation:
 *   rays pull in 1 px for 100 ms -> ease_out bloom 400 ms -> hold ->
 *   ease_in_out settle 500 ms). SUPPORT = drifting clouds (100 ms
 *   staggered bob, capped 500 ms), birds, and the rain drops (100 ms
 *   stagger, eased gravity fall, sine arc slant). TEXTURE = the static
 *   horizon/hills anchor plus Bayer-dithered drop fades at the frame
 *   edges. One wow moment per 4000 ms cycle.
 */
#include "oled_canvas.h"

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (gravity) */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {              /* symmetric swell / settle */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256 - 8;          /* -8..8: rising half sine */
    return ((kso_sin32((uint32_t)(phase & 31)) + 127) * 128) / 127;
}

/* 4x4 Bayer threshold for 1-bit fades: a pixel is on when its threshold is
   below `level` (0..16), so level simulates opacity. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static void dpx(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (uint8_t)level)
        kso_px(c, x, y, true);
}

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

/* HERO: sun ray length on a 4000 ms breathe cycle. Frame 4 anticipates
   (rays pull in 1 px), frames 5..8 bloom 9->13 px with ease_out over
   400 ms, frames 9..19 hold, frames 20..24 settle back to 10 px with
   ease_in_out over 500 ms (follow-through), the rest is stillness. */
static int sun_ray_len(uint32_t now_ms) {
    uint32_t t = now_ms % 4000u;
    int f = (int)(t / 100u);
    if (f == 4) return 9;                            /* anticipation */
    if (f >= 5 && f <= 8) {                          /* bloom, ease_out */
        int p = (f - 5) * 256 / 4;
        return 9 + (ease_out(p) * 4 + 128) / 256;
    }
    if (f >= 9 && f <= 19) return 13;                /* hold */
    if (f >= 20 && f <= 24) {                        /* settle, ease_in_out */
        int p = (f - 20) * 256 / 5;
        return 13 - (ease_in_out(p) * 3 + 128) / 256;
    }
    return 10;                                       /* rest */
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

/* Raw cloud cover from the slow sine plus wpm. */
static int cover_raw(uint32_t now_ms, uint8_t wpm) {
    int base = 40 + kso_sin32(now_ms / 1500u) * 30 / 127;    /* 10..70 */
    int cover = base + (int)wpm / 4;
    if (cover < 5) cover = 5;
    if (cover > 95) cover = 95;
    return cover;
}

/* Eased cover: glide from the previous 500 ms bucket value to the next
   with ease_out, so the bar and digits never step abruptly. */
static int cover_eased(uint32_t now_ms, uint8_t wpm) {
    uint32_t b = now_ms / 500u;
    int c0 = cover_raw(b * 500u, wpm);
    int c1 = cover_raw(b * 500u + 500u, wpm);
    int p = (int)((now_ms % 500u) * 256u / 500u);
    return c0 + (c1 - c0) * ease_out(p) / 256;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* HERO: sun with eased breathing rays */
    int ray = sun_ray_len(now);
    kso_fill_circle(c, 13, 15, 6, true);
    for (int k = 0; k < 8; k++) {
        int csn = kso_sin32((uint32_t)(k * 4 + 8));
        int sn = kso_sin32((uint32_t)(k * 4));
        kso_line(c, 13 + 8 * csn / 127, 15 + 8 * sn / 127,
                    13 + ray * csn / 127, 15 + ray * sn / 127, true);
    }

    /* SUPPORT: drifting cumulus clouds, bobbing on a staggered sine */
    for (int j = 0; j < 5; j++) {
        uint32_t h = hash32((uint32_t)j * 77u + 0xc10u);
        int spd = 6 + (int)(h % 9u);
        if ((h & 64u) != 0u) spd = -spd;
        int x = wrap_x(now, spd, (int)((h >> 8) & 31u));
        uint32_t tb = now - (uint32_t)(j % 5) * 100u;   /* 100 ms stagger */
        int y = 32 + j * 15 + (int)((h >> 13) & 3u) +
                (kso_sin32(tb / 600u + (uint32_t)j * 3u) * 2) / 127;
        cloud(c, x, y, (int)((h >> 16) % 3u));
    }

    /* birds (support): linear drift is a continuous loop per spec */
    for (int b = 0; b < 2; b++) {
        int bx = wrap_x(now, 5 + b * 2, b * 30 + 10);
        int by = 24 + b * 7 + kso_sin32(now / 300u + (uint32_t)b * 8u) / 40;
        kso_px(c, bx, by, true);
        kso_px(c, bx + 2, by, true);
        kso_px(c, bx + 1, by - 1, true);
    }

    /* TEXTURE anchor: horizon + hills hold still */
    kso_hline(c, 0, 118, 64, true);
    kso_line(c, 6, 118, 18, 110, true);
    kso_line(c, 18, 110, 30, 118, true);
    kso_draw_text(c, 2, 2, "SKY", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int cover = cover_eased(now, s->wpm);
    int rain = 0;
    if (cover > 55) {
        rain = (cover - 55) * 3;
        if (rain > 99) rain = 99;
    }

    kso_draw_text(c, 2, 4, "SKY", true);
    int bob = kso_sin32(now / 300u) / 40;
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

    /* SUPPORT: rain drops in a frame — eased gravity fall (ease_in) on a
       quantized per-drop period, 100 ms stagger (capped 500 ms), a sine
       arc slant, and Bayer fades at the top/bottom frame edges. */
    kso_rect(c, 2, 78, 60, 30, true);
    for (int i = 0; i < 10; i++) {
        uint32_t h = hash32((uint32_t)i * 7u + 1u);
        int x = 5 + (int)(h % 54u);
        uint32_t per = 800u + (uint32_t)((h >> 8) & 7u) * 100u;  /* 800..1500 ms */
        uint32_t t = now - (uint32_t)(i % 5) * 100u + (h >> 16) % per;
        int p = (int)((t % per) * 256u / per);
        int y = 80 + ease_in(p) * 26 / 256;
        x += (kso_sin32((uint32_t)(p / 16)) * 2) / 127;          /* arc */
        int level = 16;
        if (y < 84) level = 4 + (y - 80) * 3;    /* Bayer fade in at top */
        if (y > 100) level = (106 - y) * 4;      /* Bayer fade out below */
        dpx(c, x, y, level);
        dpx(c, x, y + 1, level);
    }

    kso_draw_text_centered(c, 32, 114, cover > 70 ? "STORMY" : (cover > 40 ? "CLOUDY" : "CLEAR"), true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
