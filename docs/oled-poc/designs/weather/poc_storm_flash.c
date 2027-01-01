// Animation: balanced
/*
 * PoC 303 — "Lightning Flash" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: one storm per half, both read off the same clock. A flash
 * fires on a 3600 ms cycle, choreographed in 100 ms frames: a 200 ms charge
 * (anticipation) at the end of the old cycle, a 100 ms strobe, then a
 * 200 ms afterglow (follow-through) — so the panel brightens for a moment
 * and the weather reads as lightning rather than as a static cloud.
 * Everything else is integer geometry: circles, stadium outlines, zigzags
 * and short streaks, keyed by hashed shape indices.
 *
 * Left:  filled five-circle cloud bank, rain streaks, a zigzag bolt reaching
 *        the ground, flash frame plus sky sparks, WPM digits.
 * Right: outlined three-stadium cloud, crooked bolt that re-forms with an
 *        eased reveal, dashed side frame, spark bursts that expand and fade
 *        on a 500 ms period, WPM digits, marquee layer box.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_in for bolt reveals (strike traveling down) and fade-outs,
 *   ease_out for the afterglow spark fade and burst expansion, ease_in_out
 *   for the afterglow bolt settle. Rain fall and the dashed frame stay
 *   linear (continuous loops per spec). All durations are multiples of
 *   100 ms; motion is computed per frame from now_ms.
 *   Layers: HERO (left) = the flash cycle (charge 200 ms with the cloud
 *   dimmed through the Bayer dither and a gather spark -> strobe 100 ms ->
 *   afterglow 200 ms with eased bolt reveal and Bayer fade). SUPPORT =
 *   rain streaks (100 ms stagger, capped 500 ms, Bayer edge fades), the
 *   right-half bolt (re-forms every 700 ms with a 200 ms ease_in reveal)
 *   and spark bursts (500 ms expand-with-ease_out / fade-with-ease_in
 *   cycles). TEXTURE = sky sparks and burst dots through the dither. The
 *   stadium cloud, layer box and digit readouts hold still as anchors. One
 *   wow moment per 3600 ms cycle.
 */
#include "oled_canvas.h"

#define FLASH_PERIOD 3600u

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

/* Bresenham line plotted through the Bayer dither at `level`. */
static void dline(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        dpx(c, x0, y0, level);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Filled circle plotted through the Bayer dither at `level`. */
static void dfill_circle(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r) dpx(c, cx + dx, cy + dy, level);
}

/* One avalanche mix: bolt and spark shapes key off plain integers. */
static uint32_t hash32(uint32_t v) {
    v ^= v >> 16;
    v *= 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return v;
}

/* Two or three digits of the reported speed, right aligned against x=61. */
static void wpm_digits(kso_canvas_t *c, const kso_state_t *s, int y) {
    char buf[4];
    buf[0] = (char)('0' + (s->wpm / 100u) % 10u);
    buf[1] = (char)('0' + (s->wpm / 10u) % 10u);
    buf[2] = (char)('0' + s->wpm % 10u);
    buf[3] = '\0';
    const char *digits = s->wpm >= 100u ? buf : buf + 1;
    kso_draw_text(c, 61 - kso_text_width(digits), y, digits, true);
}

/* Flash choreography on the 3600 ms cycle, in 100 ms frames:
   3400..3600 charge (anticipation), 0..100 strobe, 100..300 afterglow
   (follow-through), else calm. Returns 0 = calm, 1 = charge, 2 = strobe,
   3 = afterglow. */
static int flash_state(uint32_t t) {
    uint32_t c = t % FLASH_PERIOD;
    if (c >= 3400u) return 1;
    if (c < 100u) return 2;
    if (c < 300u) return 3;
    return 0;
}

/* Filled cloud bank: five overlapping circles, so the silhouette has no gap. */
static void cloud_bank(kso_canvas_t *c, int x0, int y0) {
    kso_fill_circle(c, x0 + 8, y0 + 6, 6, true);
    kso_fill_circle(c, x0 + 22, y0 + 2, 7, true);
    kso_fill_circle(c, x0 + 38, y0 + 7, 6, true);
    kso_fill_circle(c, x0 + 20, y0 + 15, 5, true);
    kso_fill_circle(c, x0 + 36, y0 + 16, 5, true);
}

/* Same silhouette through the Bayer dither — the 200 ms charge dim. */
static void cloud_bank_d(kso_canvas_t *c, int x0, int y0, int level) {
    dfill_circle(c, x0 + 8, y0 + 6, 6, level);
    dfill_circle(c, x0 + 22, y0 + 2, 7, level);
    dfill_circle(c, x0 + 38, y0 + 7, 6, level);
    dfill_circle(c, x0 + 20, y0 + 15, 5, level);
    dfill_circle(c, x0 + 36, y0 + 16, 5, level);
}

/* Outlined cloud: three stadium outlines stacked into one silhouette. */
static void stadium_cloud(kso_canvas_t *c, int x0, int y0) {
    kso_round_rect(c, x0, y0 + 6, 26, 12, 5, true);
    kso_round_rect(c, x0 + 14, y0, 32, 13, 6, true);
    kso_round_rect(c, x0 + 6, y0 + 15, 32, 11, 5, true);
}

/* Rain: one hashed column and per-frame speed per streak, phase wrapped
   inside the band the caller reserved, staggered 100 ms per streak (capped
   500 ms), with Bayer fades at both band edges. */
static void rain_streaks(kso_canvas_t *c, uint32_t t, int count, int y_top,
                         int y_bot) {
    int span = y_bot - y_top + 1;
    if (span < 1) span = 1;
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 3u);
        int x = 3 + (int)(h % 58u);
        int v = 3 + (int)((h >> 24) % 4u);          /* 3..6 px per frame */
        uint32_t tt = t - (uint32_t)(i % 5) * 100u;
        int y = y_top + (int)(((tt / 100u) * (uint32_t)v + (h >> 8)) %
                              (uint32_t)span);
        int rel = y - y_top;
        int level = 16;
        if (rel < 4) level = ease_out(rel * 64) * 16 / 256;
        else if (rel > span - 4)
            level = 16 - ease_in((rel - (span - 4)) * 64) * 16 / 256;
        for (int k = 0; k < 4; k++)
            dpx(c, x - k / 3, y + k, level);
    }
}

/* Zigzag strike: five segments whose sideways sway is hashed from the shape
   index, so the bolt re-forms instead of standing still. `reveal` (0..256)
   draws it progressively top-down; `level` is the Bayer dither level. */
static void bolt(kso_canvas_t *c, int x0, int top, int bottom, uint32_t shape,
                 int reveal, int level) {
    int px = x0;
    int py = top;
    for (int i = 1; i <= 5; i++) {
        if (i * 256 / 5 > reveal) break;
        int ny = top + (bottom - top) * i / 5;
        int sway = (int)(hash32(shape * 31u + (uint32_t)i) % 13u) - 6;
        int nx = x0 + sway;
        dline(c, px, py, nx, ny, level);
        px = nx;
        py = ny;
    }
}

/* Sky sparks: short ticks thrown across the sky, plotted through the Bayer
   dither at `level` (full during the strobe, fading in the afterglow). */
static void sky_sparks(kso_canvas_t *c, uint32_t t, int level) {
    for (int i = 0; i < 8; i++) {
        uint32_t h = hash32((uint32_t)i * 733u + (t / 100u) * 17u);
        int x = 4 + (int)(h % 54u);
        int y = 4 + (int)((h >> 8) % 26u);
        dpx(c, x, y, level);
        dpx(c, x + 1, y, level);
    }
}

/* Dashed side frame: a four pixel dash every eight rows, sliding downward. */
static void dashed_frame(kso_canvas_t *c, uint32_t t) {
    int slide = (int)((t / 200u) % 8u);
    for (int y = -8; y < (int)KSO_HEIGHT; y += 8) {
        kso_vline(c, 1, y + slide, 4, true);
        kso_vline(c, 62, y + slide, 4, true);
    }
}

/* Spark bursts: one dot per hashed angle on a small ring that opens with
   ease_out and Bayer-fades with ease_in on a 500 ms period, so the right
   half strobes out of step with the flash. */
static void bursts(kso_canvas_t *c, uint32_t t) {
    uint32_t shape = t / 500u;
    int p = (int)((t % 500u) * 256u / 500u);
    int grow = ease_out(p);                       /* ring opens, settles */
    int level = 16;
    if (p > 205)                                 /* last 100 ms: fade out */
        level = 16 - ease_in((p - 205) * 256 / 51) * 16 / 256;
    for (int i = 0; i < 12; i++) {
        uint32_t h = hash32((uint32_t)i * 4111u + shape * 29u);
        int cx = 8 + (int)(h % 48u);
        int cy = 46 + (int)((h >> 9) % 26u);
        int r = (1 + (int)((h >> 17) % 3u)) * grow / 256;
        int ang = (int)((h >> 20) & 31u);
        int dx = kso_sin32((uint32_t)ang);
        int dy = kso_sin32((uint32_t)ang + 8u);   /* cos is sin a quarter off */
        dpx(c, cx + dx * r / 127, cy + dy * r / 127, level);
    }
}

/* Layer name in a marquee box: long names scroll, short names sit centered. */
static void layer_box(kso_canvas_t *c, const kso_state_t *s) {
    const char *name = s->layer_name[0] ? s->layer_name : "LAYER";
    kso_round_rect(c, 2, 110, 60, 14, 4, true);
    kso_draw_marquee_centered(c, 4, 56, 113, name, s->now_ms, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    int fs = flash_state(t);
    uint32_t cyc = t % FLASH_PERIOD;

    wpm_digits(c, s, 2);
    if (fs == 1) {
        /* ANTICIPATION: 200 ms charge — cloud dimmed through the dither,
           bolt hidden, a gather spark at the bolt origin */
        cloud_bank_d(c, 4, 14, 10);
        dpx(c, 30, 36, 8);
    } else {
        cloud_bank(c, 4, 14);
    }
    rain_streaks(c, t, 18, 38, 100);
    kso_hline(c, 0, 112, (int)KSO_WIDTH, true);

    if (fs == 1) return;                          /* bolt hidden while charging */
    if (fs == 2) {
        /* strobe: flash frame, full bolt, full sparks */
        bolt(c, 30, 36, 110, t / 600u, 256, 16);
        kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
        sky_sparks(c, t, 16);
    } else if (fs == 3) {
        /* FOLLOW-THROUGH: 200 ms afterglow — bolt reveals top-down with
           ease_in (100 ms), then settles/fades with ease_in_out (100 ms);
           sparks Bayer-fade with ease_out across the whole afterglow */
        if (cyc < 200u) {
            int p = (int)((cyc - 100u) * 256u / 100u);
            bolt(c, 30, 36, 110, t / 600u, ease_in(p), 12);
        } else {
            int p = (int)((cyc - 200u) * 256u / 100u);
            bolt(c, 30, 36, 110, t / 600u, 256, 12 - ease_in_out(p) * 12 / 256);
        }
        int sp = (int)((cyc - 100u) * 256u / 200u);
        sky_sparks(c, t, 12 - ease_out(sp) * 12 / 256);
    } else {
        bolt(c, 30, 36, 110, t / 600u, 256, 16);  /* calm: bolt stands */
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    stadium_cloud(c, 8, 12);
    /* the bolt re-forms every 700 ms; each re-form reveals top-down with
       ease_in over 200 ms instead of hard-swapping shape */
    int bp = (int)((t % 700u) * 256u / 200u);
    if (bp > 256) bp = 256;
    bolt(c, 34, 38, 100, t / 700u + 5u, ease_in(bp), 16);
    dashed_frame(c, t);
    bursts(c, t);
    wpm_digits(c, s, 96);
    layer_box(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
