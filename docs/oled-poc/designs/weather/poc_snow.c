// Animation: balanced
/*
 * PoC 5 — "Snowfall" (OLED 64x128, Sofle Choc Pro).
 *
 * Gentle snowfall, deterministic from now_ms. Balanced mode: ~10 fps while
 * active, throttles when idle. Snowfall speed follows typing (wpm), so the
 * scene calms down when you stop typing.
 *
 * Left:  big six-arm snowflake ornament that breathes on a 4000 ms cycle +
 *        falling snow + "SNOW" label.
 * Right: denser snowfall + WPM readout at the bottom.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_out for the ornament bloom and flake fade-ins, ease_in for
 *   flake fade-outs (exits), ease_in_out for the ornament settle. Fall
 *   drift stays linear (continuous loop per spec). All durations are
 *   multiples of 100 ms; motion is computed per frame from now_ms.
 *   Layers: HERO = the snowflake ornament (anticipation: contracts 1 px for
 *   100 ms -> ease_out bloom 25->28 px over 400 ms -> hold -> ease_in_out
 *   settle over 500 ms; tip shimmer follows 100 ms after the bloom lands
 *   and Bayer-fades over 300 ms). SUPPORT = falling flakes, staggered
 *   100 ms per flake (capped 500 ms), swaying on a 300 ms sine arc with
 *   eased Bayer fades at both span edges. TEXTURE = the dithered edge
 *   fades; labels and ground line hold still as anchors. Restraint: the
 *   old binary 500 ms tip blink is replaced by the single eased shimmer.
 *   One wow moment per 4000 ms breath.
 */
#include "oled_canvas.h"

#define SNOW_FLAKES 26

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

static uint8_t snow_seed(int i) {
    uint32_t n = (uint32_t)i * 2654435761u + 97u;
    return (uint8_t)(n >> 24);
}

/* HERO: ornament arm length on a 4000 ms breathe cycle — frame 6
   anticipates (contracts 1 px), frames 7..10 bloom 25->28 with ease_out
   over 400 ms, frames 11..24 hold, frames 25..29 settle back to 26 with
   ease_in_out over 500 ms (follow-through). */
static int flake_r(int f) {
    if (f == 6) return 25;                            /* anticipation */
    if (f >= 7 && f <= 10) {                          /* bloom, ease_out */
        int p = (f - 7) * 256 / 4;
        return 25 + (ease_out(p) * 3 + 128) / 256;
    }
    if (f >= 11 && f <= 24) return 28;                /* hold */
    if (f >= 25 && f <= 29) {                         /* settle, ease_in_out */
        int p = (f - 25) * 256 / 5;
        return 28 - (ease_in_out(p) * 2 + 128) / 256;
    }
    return 26;
}

/* Falling snow between y0..y1; speed in px per 100 ms frame, grows with
 * wpm. Flakes are staggered 100 ms per index (capped 500 ms), sway on a
 * 300 ms sine arc, and fade through the Bayer dither at both span edges
 * (ease_out in, ease_in out). */
static void snowfall(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                     int base) {
    int span = y1 - y0;
    if (span <= 0) return;
    int speed = (base * 5) / 2 + (int)s->wpm / 20;   /* px per frame */
    for (int i = 0; i < SNOW_FLAKES; i++) {
        uint8_t seed = snow_seed(i);
        int x0 = seed % 64;
        int fall = speed + ((seed >> 4) % 4) * 2;
        uint32_t t = s->now_ms - (uint32_t)(i % 5) * 100u;   /* stagger */
        int y = y0 + (int)(((t / 100u) * (uint32_t)fall + (uint32_t)seed * 53u) %
                           (uint32_t)span);
        int sway = (kso_sin32(t / 300u + (uint32_t)i * 5u) * 3) / 127;
        int x = x0 + sway;
        int rel = y - y0;
        int level = 16;
        if (rel < 6) level = ease_out(rel * 256 / 6) * 16 / 256;
        else if (rel > span - 6)
            level = 16 - ease_in((rel - (span - 6)) * 256 / 6) * 16 / 256;
        if (i % 3 == 0) {
            /* bigger flake: plus shape */
            dpx(c, x, y, level);
            dpx(c, x - 1, y, level);
            dpx(c, x + 1, y, level);
            dpx(c, x, y - 1, level);
            dpx(c, x, y + 1, level);
        } else {
            dpx(c, x, y, level);
        }
    }
}

/* Six-arm snowflake ornament centered at (cx,cy), arm length r. */
static void snowflake(kso_canvas_t *c, int cx, int cy, int r) {
    /* arms at 90, 30, 150 degrees (and opposites): (dx,dy) pairs */
    static const int8_t ARMS[6][2] = {
        {0, -1}, {7, -4}, {-7, -4}, {0, 1}, {7, 4}, {-7, 4}
    };
    for (int a = 0; a < 6; a++) {
        int ex = cx + ARMS[a][0] * r / 7;
        int ey = cy + ARMS[a][1] * r / 7;
        kso_line(c, cx, cy, ex, ey, true);
        /* small branch ticks near the tip */
        int bx = cx + ARMS[a][0] * r / 7 * 2 / 3;
        int by = cy + ARMS[a][1] * r / 7 * 2 / 3;
        kso_px(c, bx + ARMS[a][1] / 2, by - ARMS[a][0] / 2, true);
        kso_px(c, bx - ARMS[a][1] / 2, by + ARMS[a][0] / 2, true);
    }
    kso_fill_circle(c, cx, cy, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int f = (int)((s->now_ms % 4000u) / 100u);
    int r = flake_r(f);
    snowflake(c, 32, 52, r);
    /* FOLLOW-THROUGH: tip shimmer 100..300 ms after the bloom lands,
       Bayer-fading out (replaces the old binary blink) */
    if (f >= 11 && f <= 13) {
        int level = 12 - (f - 11) * 4;
        dpx(c, 32, 52 - r, level);
        dpx(c, 32, 52 + r, level);
    }
    snowfall(c, s, 0, 30, 2);
    snowfall(c, s, 84, 128, 3);
    kso_draw_text_centered(c, 32, 2, "SNOW", true);
    kso_draw_text_centered(c, 32, 118, "LET IT SNOW", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    snowfall(c, s, 0, 108, 4);
    kso_hline(c, 0, 109, 64, true);
    kso_draw_text(c, 2, 114, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 26, 114, n, true);
    kso_draw_text(c, 44, 114, "FLAKES", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
