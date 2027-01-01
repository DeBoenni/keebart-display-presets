// Animation: balanced
/*
 * PoC — "Ocean Dream" aquarium (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, throttles when idle. Every pixel is a
 * pure function of (state, now_ms) — nothing is remembered between frames, so
 * rendering is fully deterministic. Typing stirs the tank: a "current" level
 * 0..6 (wpm + press recency) speeds up the bubbles and the fish, and the
 * water calms down again when you stop typing.
 *
 * Left:  sand line with dotted texture, three seaweed strands swaying, two
 *        fish (twin-blob bodies, flapping triangle tails) swimming sine
 *        paths at different depths, five bubbles rising past them.
 * Right: crescent moon with a shimmering dotted diagonal glint band, a school
 *        of four smaller fish, eight bubbles, DEPTH = total presses and a
 *        WPM meter (digits above an arrow over a bar).
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms and all drift is quantized to 100 ms frames.
 *   HERO    — a current surge every 6000 ms: 100 ms anticipation (the water
 *             stills), a 500 ms ease-out swell (+3 current), a 300 ms hold,
 *             then a 400 ms ease-in-out settle — the whole tank stirs and
 *             calms again.
 *   SUPPORT — fish swim sine paths (naturally eased) with quantized tail
 *             flaps; the school's flaps are staggered 100 ms per fish (cap
 *             500 ms); bubbles rise on frame-quantized loops and Bayer-fade
 *             out at the surface (follow-through: they dissolve, not pop).
 *   TEXTURE — the moonlight glint shimmers through Bayer density (was
 *             binary dots); seaweed sways on quantized 500 ms sines.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define OD_CYCLE 6000u

/* Current surge envelope; e = ms into the 6000 ms cycle.
 * [0,100) anticipation -1 (water stills), [100,600) ease-out swell
 * -1 -> +3, [600,900) hold +3, [900,1300) ease-in-out settle -> 0. */
static int surge_of(uint32_t e) {
    if (e < 100u) return -1;                       /* anticipation */
    if (e < 600u) {
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -1 + (4 * t) / 256;
    }
    if (e < 900u) return 3;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 3 - (3 * t) / 256;
    }
    return 0;
}

/* Water current 0..6: calm when idle, brisk while typing, plus the surge. */
static int current_of(const kso_state_t *s) {
    int cur = (int)s->wpm / 16;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 3000u) cur += (int)((3000u - since) / 1000u);  /* +0..3 */
    }
    cur += surge_of(s->now_ms % OD_CYCLE);
    if (cur > 6) cur = 6;
    if (cur < 0) cur = 0;
    return cur;
}

/* Hollow ring of radius r (1..3): one rising air bubble, plotted through
 * Bayer dither so `level` fades it near the surface. */
static void bubble_ring(kso_canvas_t *c, int x, int y, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 > (r - 1) * (r - 1)) px_dither(c, x + dx, y + dy, level);
        }
    }
}

/* count bubbles climbing the whole column; ms_per_px sets the rise speed
 * (quantized to whole frames), x sways gently and sizes vary r_lo..r_hi.
 * Bubbles Bayer-fade out in the top 32 px (they dissolve at the surface). */
static void rising_bubbles(kso_canvas_t *c, const kso_state_t *s, int count,
                           int ms_per_px, int r_lo, int r_hi) {
    for (int i = 0; i < count; i++) {
        uint32_t seed = (uint32_t)i * 37u + 11u;
        int speed = ms_per_px + (int)(seed % 3u);
        if (speed < 100) speed = 100;                 /* >= 1 frame per px */
        uint32_t fpp = 100u / (uint32_t)speed;        /* frames per px */
        if (fpp == 0u) fpp = 1u;
        int r = r_lo + i % (r_hi - r_lo + 1);
        int y = (int)((seed * 5u - (s->now_ms / 100u) / fpp) % 128u);
        int x = 3 + (int)(seed * 7u % 58u)
              + kso_sin32(s->now_ms / 400u + seed) * 2 / 127;
        int level = y < 32 ? y * 16 / 32 : 16;        /* surface fade */
        bubble_ring(c, x, y, r, level);
    }
}

/* Fish facing dir (-1 = left, +1 = right): head and belly blobs, punched eye,
 * triangle tail flapping between two angles (frame quantized to 200 ms). */
static void draw_fish(kso_canvas_t *c, int hx, int y, int r, int dir, uint32_t frame) {
    int behind = -dir;                        /* body and tail trail the head */
    kso_fill_circle(c, hx, y, r, true);
    kso_fill_circle(c, hx + behind * r, y, r > 2 ? r - 1 : r, true);
    kso_px(c, hx + dir * (r / 2), y - 1, false);          /* eye */
    int bx = hx + behind * (2 * r - 1);                   /* tail root */
    int tlen = r + 2;
    int tilt = ((frame & 1u) != 0u) ? 1 : -1;             /* two tail angles */
    int amp = r / 2 + 1;
    for (int i = 0; i <= tlen; i++) {
        int yc = y + (tilt * (amp * i)) / tlen;
        int half = (r * (tlen - i)) / (2 * tlen);         /* taper to a tip */
        kso_vline(c, bx + behind * i, yc - half, 2 * half + 1, true);
    }
}

/* Head-x of a fish wrapping across the canvas; ms_per_px is quantized to
 * whole 100 ms frames per pixel (continuous swim stays linear). */
static int fish_hx(uint32_t now_ms, uint32_t offset, int r, int dir, int ms_per_px) {
    int tlen = r + 2;
    uint32_t span = 66u + 3u * (uint32_t)r + (uint32_t)tlen;
    if (ms_per_px < 100) ms_per_px = 100;
    uint32_t fpp = 100u / (uint32_t)ms_per_px;
    if (fpp == 0u) fpp = 1u;
    uint32_t p = (offset + (now_ms / 100u) / fpp) % span;
    if (dir < 0) return 65 + r - (int)p;
    return (int)p - r - 1;
}

/* Seaweed strand: chain of six short segments, each x-wobbled by the sine
 * on a quantized 500 ms beat. */
static void seaweed(kso_canvas_t *c, uint32_t now_ms, int base_x, int strand) {
    for (int seg = 0; seg < 6; seg++) {
        int wob = kso_sin32(now_ms / 500u + (uint32_t)(strand * 8 + seg)) * 4 / 127;
        kso_vline(c, base_x + wob, 117 - seg * 5, 5, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int cur = current_of(s);
    int swim = 75 - cur * 6;                   /* ms per px, faster while typing */

    seaweed(c, s->now_ms, 8, 0);
    seaweed(c, s->now_ms, 31, 1);
    seaweed(c, s->now_ms, 55, 2);

    kso_hline(c, 0, 122, 64, true);           /* sand */
    for (int x = 1; x < 64; x += 5) kso_px(c, x, 125, true);

    /* two fish at different depths, drifting opposite ways on sine paths */
    draw_fish(c, fish_hx(s->now_ms, 30u, 4, -1, swim),
              40 + kso_sin32(s->now_ms / 900u) * 6 / 127,
              4, -1, s->now_ms / 200u);
    draw_fish(c, fish_hx(s->now_ms, 9000u, 3, 1, swim + 20),
              86 + kso_sin32(s->now_ms / 700u + 11u) * 5 / 127,
              3, 1, s->now_ms / 200u + 7u);

    rising_bubbles(c, s, 5, 42 - cur * 5, 2, 3);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int cur = current_of(s);

    /* dotted diagonal moonlight glint band, shimmering through Bayer
     * density on a quantized 300 ms beat (TEXTURE) */
    for (int k = 0; k < 3; k++) {
        for (int x = 0; x < 64; x++) {
            int y = 2 + k * 5 + x / 5;
            int on = ((x + k * 9 + (int)(s->now_ms / 300u)) % 6) < 2;
            px_dither(c, x, y, on ? 16 : 6);
        }
    }
    kso_fill_circle(c, 56, 9, 5, true);        /* crescent moon */
    kso_fill_circle(c, 53, 7, 4, false);

    /* school of four small fish keeping formation; tail flaps staggered
     * 100 ms per fish (cap 500 ms) */
    static const int8_t DX[4] = {0, 9, -8, 4};
    static const int8_t DY[4] = {0, -6, 5, 8};
    int base = fish_hx(s->now_ms, 300u, 2, -1, 48 - cur * 4);
    for (int i = 0; i < 4; i++) {
        int hx = base + DX[i] + kso_sin32(s->now_ms / 1100u + (uint32_t)i * 3u) * 2 / 127;
        int y = 48 + DY[i] + kso_sin32(s->now_ms / 800u + (uint32_t)i * 9u) * 3 / 127;
        draw_fish(c, hx, y, 2, -1, s->now_ms / 200u + (uint32_t)i);
    }

    rising_bubbles(c, s, 8, 36 - cur * 5, 1, 3);

    /* DEPTH = total presses (odometer readout, saturates at 99999) */
    {
        uint32_t total = s->left_presses + s->right_presses;
        if (total > 99999u) total = 99999u;
        char buf[6];
        int n = 5;
        buf[5] = '\0';
        do {
            buf[--n] = (char)('0' + total % 10u);
            total /= 10u;
        } while (total != 0u);
        kso_draw_text(c, 1, 102, "DEPTH", true);
        kso_draw_text(c, 62 - kso_text_width(&buf[n]), 102, &buf[n], true);
    }

    /* WPM meter: digits above an arrow pointing at the bar fill */
    {
        int wpm = s->wpm;
        if (wpm > 120) wpm = 120;
        char n[4] = {
            (char)('0' + (s->wpm / 100u) % 10u),
            (char)('0' + (s->wpm / 10u) % 10u),
            (char)('0' + s->wpm % 10u),
            '\0'
        };
        kso_draw_text(c, 1, 110, "WPM", true);
        kso_draw_text(c, 62 - kso_text_width(n), 110, n, true);
        int fill = 1 + wpm * 61 / 120;
        kso_hline(c, fill - 2, 117, 5, true);  /* arrow head, widest on top */
        kso_hline(c, fill - 1, 118, 3, true);
        kso_px(c, fill, 119, true);            /* apex touching the bar */
        kso_hline(c, 1, 121, 62, true);        /* track */
        kso_hline(c, 1, 120, fill, true);      /* 2px fill */
        kso_hline(c, 1, 121, fill, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
