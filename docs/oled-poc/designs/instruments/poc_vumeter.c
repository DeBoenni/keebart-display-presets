// Animation: always
/*
 * PoC 22 — "VU Meter" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode, ~10 fps. wpm sets a level target in half steps; a file-local
 * needle follows it with a time-scaled step, so identical timestamps draw
 * identical frames. A live dot bounces along the scale while awake.
 *
 * Left:  arc scale with ticks, needle, pivot dot and a decaying peak tick.
 * Right: two channel bars with peak trails, a numeric peak and dB labels.
 *
 * Motion: easing family = ease-out for the press boost decay (900 ms) on top
 *         of the existing fast-attack/slow-release needle smoothing; the
 *         peak-hold fall stays linear (real-meter behavior, quantized to
 *         100 ms). HERO = needle; SUPPORT = channel bars (Bayer-dithered
 *         peak trails) and live dot (sine glide, eased at both ends);
 *         TEXTURE = needle tremble. Anticipation: the needle counter-moves
 *         1 half step down during the first 100 ms after a press before
 *         attacking upward. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the press boost decay; peak trails fade via 4x4 Bayer
 * ordered dithering. The peak-hold fall stays linear (real-meter behavior).
 * All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define VU_POS  16                  /* needle travel: 16 half steps = 90 deg */
#define VU_CX   32
#define VU_CY   74
#define VU_ARC  44                  /* scale radius, px */
#define VU_ARM  40                  /* needle length, px */

static int vu_needle;               /* smoothed level, 0..VU_POS */
static int vu_peak;                 /* left peak-hold position, 0..VU_POS */
static int vu_rpeak;                /* right peak-hold position, 0..VU_POS */
static uint32_t vu_level_ms;
static uint32_t vu_peak_ms;
static uint32_t vu_rpeak_ms;

/* Level target 0..VU_POS: wpm plus a short boost right after a keypress.
 * The boost decays with ease-out (fast at first, gentle tail). */
static int vu_target(const kso_state_t *s) {
    int w = (int)s->wpm;
    if (w > 150) w = 150;
    int lvl = w * VU_POS / 150;
    uint32_t since = s->now_ms - s->last_press_ms;      /* wrap-safe */
    if (since < 900u) {
        lvl += ease_out((int)((900u - since) * 256u / 900u)) * 4 / 256;
    }
    return lvl > VU_POS ? VU_POS : lvl;
}

/* Dial point for position p: 0..VU_POS half steps from -45 to +45 degrees. */
static void vu_point(int p, int r, int *ox, int *oy) {
    uint32_t ph = 28u + (uint32_t)(p >> 1);             /* phase 28 = -45 deg */
    int f = p & 1;                                      /* blend to the next step */
    int sn = (kso_sin32(ph) * (2 - f) + kso_sin32(ph + 1u) * f) / 2;
    int cs = (kso_sin32(ph + 8u) * (2 - f) + kso_sin32(ph + 9u) * f) / 2;
    *ox = VU_CX + sn * r / 127;
    *oy = VU_CY - cs * r / 127;
}

/* One smoothing step per frame, sized by elapsed time: attack fast, release slow. */
static int vu_level(const kso_state_t *s) {
    uint32_t dt = s->now_ms - vu_level_ms;
    vu_level_ms = s->now_ms;
    if (dt > 120u) dt = 120u;
    int gap = vu_target(s) - vu_needle;
    if (gap > 0) {
        int step = gap * (int)dt / 25 + 1;
        vu_needle += step < gap ? step : gap;
    } else if (gap < 0) {
        int step = -gap * (int)dt / 50 + 1;
        vu_needle -= step < -gap ? step : -gap;
    }
    return vu_needle;
}

/* Peak hold: jumps up with the level, then falls a half step per 120 ms. */
static int vu_hold(int level, uint32_t *stamp, int *hold, const kso_state_t *s) {
    uint32_t dt = s->now_ms - *stamp;
    *stamp = s->now_ms;
    if (level >= *hold) {
        *hold = level;
    } else {
        int drop = (int)(dt / 100u);   /* quantized to the 100 ms frame grid */
        if (drop < 1) drop = 1;
        *hold = *hold > drop ? *hold - drop : 0;
    }
    return *hold;
}

/* Needle angle in half steps; the tremble grows with typing speed.
 * Anticipation: for the first 100 ms after a press, the needle
 * counter-moves 1 half step down before attacking upward. */
static int vu_angle(const kso_state_t *s, int level) {
    int w = (int)s->wpm;
    if (w > 120) w = 120;
    int a = level + kso_sin32(s->now_ms / 26u) * (1 + w / 40) / 127;
    if (s->last_press_ms != 0u) {
        uint32_t age = s->now_ms - s->last_press_ms;
        if (age < 100u && vu_target(s) > level) a -= 1;
    }
    if (a < 0) return 0;
    return a > VU_POS ? VU_POS : a;
}

/* Scale arc as short chords, with ticks that point inward. */
static void vu_scale(kso_canvas_t *c) {
    int x0, y0, x1, y1;
    vu_point(0, VU_ARC, &x0, &y0);
    for (int p = 2; p <= VU_POS; p += 2) {
        vu_point(p, VU_ARC, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        x0 = x1; y0 = y1;
    }
    for (int p = 0; p <= VU_POS; p += 2) {
        int inner = (p & 6) == 0 ? 37 : 40;             /* long ticks on the quarters */
        vu_point(p, VU_ARC - 1, &x0, &y0);
        vu_point(p, inner, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
    }
}

static void vu_left(kso_canvas_t *c, const kso_state_t *s) {
    int level = vu_level(s);
    int a = vu_angle(s, level);
    int peak = vu_hold(level, &vu_peak_ms, &vu_peak, s);
    int x, y;

    vu_scale(c);

    /* live dot: glides on a sine (eased at both ends) instead of a linear
     * triangle walk */
    int walk = (kso_sin32(s->now_ms / 50u) + 127) * VU_POS / 254;
    vu_point(walk, VU_ARC - 7, &x, &y);
    kso_fill_circle(c, x, y, 1, true);

    vu_point(a, VU_ARM, &x, &y);                        /* needle and its tail */
    kso_line(c, VU_CX, VU_CY, x, y, true);
    kso_line(c, VU_CX, VU_CY, VU_CX, VU_CY + 7, true);
    kso_fill_circle(c, VU_CX, VU_CY, 2, true);

    vu_point(peak, VU_ARC + 3, &x, &y);                 /* peak-hold tick on the rim */
    kso_px(c, x - 1, y, true);
    kso_px(c, x, y, true);
    kso_px(c, x + 1, y, true);

    kso_fill_round_rect(c, 2, 4, 60, 14, 4, true);
    kso_draw_text_centered(c, 32, 8, "VU METER", false);
    kso_hline(c, 2, 88, 60, true);
    kso_draw_text(c, 2, 96, "PEAK", true);
    kso_draw_text(c, 2, 112, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u), (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u), '\0'
    };
    kso_draw_text(c, 26, 112, n, true);
    char hold[3] = {(char)('0' + peak / 10), (char)('0' + peak % 10), '\0'};
    kso_draw_text(c, 46, 96, hold, true);
}

/* Channel level with a fast wobble, so both bars stay alive while typing. */
static int vu_channel(const kso_state_t *s, uint32_t off) {
    int lvl = vu_target(s) + kso_sin32(s->now_ms / 26u + off) * 3 / 127;
    if (lvl < 0) return 0;
    return lvl > VU_POS ? VU_POS : lvl;
}

/* Channel bar: solid to the level, Bayer-dithered peak trail past it. */
static void vu_bar(kso_canvas_t *c, int y, int lvl, int peak, char tag) {
    kso_rect(c, 10, y, 52, 16, true);
    int wl = lvl * 48 / VU_POS;
    int wp = peak * 48 / VU_POS;
    if (wl > 0) kso_fill_rect(c, 12, y + 2, wl, 12, true);
    if (wp > wl) {
        /* peak trail fades through Bayer dither from the level to the peak
         * instead of a solid line */
        int span = wp - wl;
        for (int i = 0; i < span; i++) {
            int op = 16 - i * 16 / span;
            if (dither_on(12 + wl + i, y + 8, op)) kso_px(c, 12 + wl + i, y + 8, true);
        }
    }
    kso_draw_char(c, 2, y + 5, tag, true);
}

static void vu_right(kso_canvas_t *c, const kso_state_t *s) {
    int l = vu_channel(s, 0u);
    int r = vu_channel(s, 11u);
    int peak = vu_hold(l > r ? l : r, &vu_rpeak_ms, &vu_rpeak, s);
    char hold[3] = {(char)('0' + peak / 10), (char)('0' + peak % 10), '\0'};

    kso_draw_text(c, 2, 2, "PEAK", true);                /* numeric peak, segments */
    kso_draw_text(c, 50, 2, hold, true);

    vu_bar(c, 14, l, peak, 'L');
    vu_bar(c, 36, r, peak, 'R');

    kso_draw_text(c, 2, 60, "-30", true);               /* dB labels */
    kso_draw_text(c, 26, 60, "-15", true);
    kso_draw_text(c, 58, 60, "0", true);
    kso_hline(c, 10, 70, 52, true);                     /* bar ruler */
    kso_vline(c, 10, 70, 3, true);
    kso_vline(c, 35, 70, 3, true);
    kso_vline(c, 61, 70, 3, true);

    kso_rect(c, 4, 80, 56, 14, true);                   /* peak hold bar */
    int w = peak * 52 / VU_POS;
    if (w > 0) kso_fill_rect(c, 6, 82, w, 10, true);
    kso_draw_text_centered(c, 32, 100, "PEAK HOLD", true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 112, lname, s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) vu_left(c, s);
    else vu_right(c, s);
}
