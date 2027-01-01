// Animation: balanced
/*
 * PoC 86 — "Fog Bank" (OLED 64x128, Sofle Choc Pro).
 *
 * Drifting fog over a moonlit horizon: five horizontal dithered bands
 * scroll at different signed speeds; 8x8 hash cells are punched out so the
 * fog reads as blobs, not a grid. Balanced mode: redraws while active,
 * throttles when idle.
 * Inspired by TurtleAnimations legacy/aurora_dots.py (density-graded dot
 * curtains drifting across a night sky).
 *
 * Left:  moon with craters and an eased halo, twinkling stars, five
 *        scrolling fog bands, horizon line and pine silhouettes, FOG label.
 * Right: visibility % (gusts and typing stir the fog), a wind arrow whose
 *        direction flips in hash-of-time buckets with a choreographed
 *        transition, a live fog strip, gust value.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_out for the halo bloom and the arrow label's follow-through
 *   fade-in, ease_in for the old label's exit fade, ease_in_out for the
 *   halo settle and the arrow's direction glide. Band scroll and fog drift
 *   stay linear (continuous loops per spec). All transition durations are
 *   multiples of 100 ms; motion is computed per frame.
 *   Layers: HERO (left) = the moon halo on a 5000 ms cycle (anticipation
 *   contract 100 ms -> ease_out bloom 400 ms -> hold -> ease_in_out settle
 *   1000 ms). HERO (right) = the wind arrow flip (100 ms anticipation
 *   retract -> 300 ms ease_in_out glide -> label follows 100 ms later with
 *   a Bayer fade). SUPPORT = scrolling fog bands, live fog strip. TEXTURE =
 *   Bayer-twinkling stars and breathing band density. Fades use the 4x4
 *   Bayer matrix (BAYER4) throughout; one wow moment per 5000 ms cycle.
 */
#include "oled_canvas.h"

#define FOG_BANDS 5

/* --- Motion language (MOTION_SPEC.md): fixed-point easing on kso_sin32 --- */
/* t in [0,256] maps to an eased value in [0,256]. */
static int ease_out(int t) {                 /* decelerate into rest */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {                  /* accelerate away (exits) */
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

/* Centered text drawn through the Bayer dither at `level` (0..16). */
static void draw_text_d(kso_canvas_t *c, int cx, int y, const char *text,
                        int level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) dpx(c, x + col, y + row, level);
            }
        }
    }
}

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

/* HERO (left): halo dither level on a 5000 ms breathe cycle — frame 10
   anticipates (contracts), frames 11..14 bloom with ease_out over 400 ms,
   frames 15..29 hold, frames 30..39 settle with ease_in_out over 1000 ms. */
static int halo_level(uint32_t now_ms) {
    uint32_t t = now_ms % 5000u;
    int f = (int)(t / 100u);
    if (f == 10) return 2;                            /* anticipation */
    if (f >= 11 && f <= 14) {                         /* bloom, ease_out */
        int p = (f - 11) * 256 / 4;
        return 2 + (ease_out(p) * 10 + 128) / 256;
    }
    if (f >= 15 && f <= 29) return 12;                /* hold */
    if (f >= 30 && f <= 39) {                         /* settle, ease_in_out */
        int p = (f - 30) * 256 / 10;
        return 12 - (ease_in_out(p) * 10 + 128) / 256;
    }
    return 2;                                         /* base glow */
}

/* Dithered halo ring around the moon at (46, 22), radius 11. */
static void moon_halo(kso_canvas_t *c, int level) {
    for (int a = 0; a < 32; a++) {
        int x = 46 + (kso_sin32((uint32_t)(a + 8)) * 11) / 127;
        int y = 22 + (kso_sin32((uint32_t)a) * 11) / 127;
        dpx(c, x, y, level);
    }
}

static void fog_band(kso_canvas_t *c, uint32_t now_ms, int i, int y0, int h) {
    int d = band_dens(i);
    int off = scroll_off(now_ms, band_spd(i));
    uint32_t cell_t = now_ms / 2400u;
    /* TEXTURE: density breathes on a slow 2000 ms sine around d*4 (of 16) */
    int level = d * 4 + (kso_sin32(now_ms / 2000u + (uint32_t)i * 7u) + 127) / 64;
    if (level > 16) level = 16;
    for (int y = y0; y < y0 + h && y < 112; y++) {
        for (int x = 0; x < 64; x++) {
            uint32_t cell = hash32((uint32_t)(x >> 3) + (uint32_t)(y >> 3) * 8u +
                                   (uint32_t)i * 131u + cell_t * 7u);
            if ((cell & 3u) == 3u) continue;   /* hole in the fog */
            if (BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)(x + off) & 3u)] <
                (uint8_t)level)
                kso_px(c, x, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;

    /* TEXTURE: twinkling stars — Bayer level oscillates on a 600 ms sine
       instead of a binary on/off blink */
    for (int i = 0; i < 16; i++) {
        int x = (int)(hash32((uint32_t)i * 3u + 11u) & 63u);
        int y = 4 + (int)(hash32((uint32_t)i * 5u + 7u) % 56u);
        int level = 8 + (kso_sin32(now / 600u + (uint32_t)i * 5u) * 8) / 127;
        dpx(c, x, y, level);
        if ((hash32((uint32_t)i + 99u) & 7u) == 0u) {
            dpx(c, x + 1, y, level / 2);
            dpx(c, x, y + 1, level / 2);
        }
    }

    /* moon with craters, plus the eased halo (hero) */
    kso_fill_circle(c, 46, 22, 9, true);
    kso_px(c, 43, 20, false); kso_px(c, 44, 20, false); kso_px(c, 43, 21, false);
    kso_px(c, 49, 25, false); kso_px(c, 50, 25, false); kso_px(c, 49, 26, false);
    kso_px(c, 47, 18, false); kso_px(c, 48, 18, false);
    moon_halo(c, halo_level(now));

    /* SUPPORT: fog bands drifting over moon and sky */
    for (int i = 0; i < FOG_BANDS; i++) {
        fog_band(c, now, i, 28 + i * 14, 9 + (int)(hash32((uint32_t)i ^ 0xbeefu) % 5u));
    }

    /* anchor: horizon + pine silhouettes hold still */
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
    int gust = kso_sin32(now / 200u);                    /* -127..127 */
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

    /* HERO (right): wind arrow. Direction flips in 5000 ms hash buckets and
       the flip is choreographed: a 100 ms anticipation retract at the end
       of the old bucket, a 300 ms ease_in_out head glide at the start of
       the new one, then the label follows 100 ms after the arrow lands
       (Bayer fade-in); the old label exits with an ease_in fade. */
    uint32_t bucket = now / 5000u;
    uint32_t t_in = now % 5000u;
    int dir = (hash32(bucket ^ 0x77u) & 1u) ? 1 : -1;
    int prev_dir = (hash32((bucket - 1u) ^ 0x77u) & 1u) ? 1 : -1;
    int next_dir = (hash32((bucket + 1u) ^ 0x77u) & 1u) ? 1 : -1;
    int ag = gust < 0 ? -gust : gust;
    int len = 10 + (int)s->wpm / 5 + ag / 12;
    if (len > 26) len = 26;
    int y = 58;
    int head = 32 + dir * (len / 2);
    int tail = 32 - dir * (len / 2);
    bool flipping = dir != prev_dir;
    if (flipping && t_in < 300u) {
        int p = (int)(t_in * 256u / 300u);
        int old_head = 32 + prev_dir * (len / 2);
        head = old_head + (head - old_head) * ease_in_out(p) / 256;
    } else if (!flipping && next_dir != dir && t_in >= 4900u) {
        head -= dir * 2;                       /* anticipation retract */
    }
    kso_line(c, tail, y, head, y, true);
    kso_line(c, head, y, head - dir * 5, y - 3, true);
    kso_line(c, head, y, head - dir * 5, y + 3, true);

    const char *label = dir > 0 ? "WIND >E" : "WIND <W";
    int label_level = 16;
    if (flipping && t_in < 400u) {
        /* old label exits, accelerating away (ease_in) */
        int p = (int)(t_in * 256u / 400u);
        label_level = 16 - ease_in(p) * 16 / 256;
        label = prev_dir > 0 ? "WIND >E" : "WIND <W";
    } else if (flipping && t_in < 600u) {
        /* follow-through: new label fades in 100 ms after the arrow lands */
        int p = (int)((t_in - 400u) * 256u / 200u);
        label_level = (ease_out(p) * 16 + 128) / 256;
    }
    draw_text_d(c, 32, 68, label, label_level);

    /* SUPPORT: live fog strip scrolling at fixed speed */
    int off = scroll_off(now, 7);
    for (int y2 = 92; y2 < 104; y2++) {
        for (int x = 0; x < 64; x++) {
            if (BAYER4[((unsigned)y2 & 3u) * 4u + ((unsigned)(x + off) & 3u)] < 8u)
                kso_px(c, x, y2, true);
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
