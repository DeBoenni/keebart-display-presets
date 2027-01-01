// Animation: always
/*
 * PoC 22 — "Wind" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: free-running field. Streak speed and the gust envelope follow
 * wpm + typing recency, so the air calms down when typing stops.
 *
 * Left:  horizontal streak lines sweep left across the half at per-streak
 *        speeds, bowing on a slow sine; a global gust envelope swells and
 *        relaxes the whole field on a 3000 ms cycle.
 * Right: layered dune contour curves breathing near the bottom (amplitude
 *        follows the gust), with a WPM readout and vertical speed bars
 *        scaled by wind speed.
 *
 * Motion: (language per docs/oled-poc/MOTION_SPEC.md)
 *   Easing: ease_out for the gust swell, the typing-recency decay and
 *   streak fade-ins, ease_in for streak fade-outs, ease_in_out for the
 *   gust relax. All durations are multiples of 100 ms; motion is computed
 *   per frame from now_ms.
 *   Layers: HERO = the global gust envelope (anticipation: a 100 ms lull
 *   that shortens streaks 2 px and dims them -> ease_out swell over 500 ms
 *   -> hold -> ease_in_out relax over 700 ms as follow-through). SUPPORT =
 *   the ten streaks (100 ms stagger, capped 500 ms; 1 px sine bow arc;
 *   eased Bayer fades at both ends of the sweep) and the dune contours
 *   (100 ms stagger per layer, amplitude coupled to the gust). TEXTURE =
 *   the dithered edge fades. The labels and readouts hold still as
 *   anchors. One wow moment per 3000 ms gust.
 */
#include "oled_canvas.h"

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

/* Wind speed 1..8 from wpm + typing recency. The recency bonus decays with
   ease_out over 3000 ms, so the air calms down organically when typing
   stops instead of stepping down. */
static int wind_speed(const kso_state_t *s) {
    int w = 1 + (int)s->wpm / 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 3000u)
            w += (256 - ease_out((int)(since * 256u / 3000u))) * 6 / 256;
    }
    if (w > 8) w = 8;
    return w;
}

/* HERO: global gust envelope (0..256, negative = lull) on a 3000 ms cycle.
   Frame 4 anticipates (lull: streaks shorten and dim), frames 5..9 swell
   with ease_out over 500 ms, frames 10..19 hold, frames 20..26 relax with
   ease_in_out over 700 ms (follow-through). */
static int gust_env(int f) {
    if (f == 4) return -64;                           /* anticipation lull */
    if (f >= 5 && f <= 9) {                           /* swell, ease_out */
        int p = (f - 5) * 256 / 5;
        return ease_out(p);
    }
    if (f >= 10 && f <= 19) return 256;               /* hold */
    if (f >= 20 && f <= 26) {                         /* relax, ease_in_out */
        int p = (f - 20) * 256 / 7;
        return 256 - ease_in_out(p);
    }
    return 0;
}

/* Ten streaks sweeping left; the gust envelope lengthens, speeds and (on
   the lull frame) dims them. Streaks are staggered 100 ms (capped 500 ms),
   bow 1 px on a 300 ms sine arc, and fade through the Bayer dither at both
   ends of the sweep (ease_out in, ease_in out). */
static void streaks(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int f = (int)((now % 3000u) / 100u);
    int env = gust_env(f);
    int base = wind_speed(s);
    for (int i = 0; i < 10; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + 555u;
        int len = 6 + (int)((n >> 6) % 15u);          /* 6..20 px */
        int y = 8 + i * 12 +
                (kso_sin32(now / 700u + (uint32_t)i * 5u) * 2) / 127;
        int speed = base + (int)((n >> 2) & 3u);
        int gust = (kso_sin32(now / 200u + (uint32_t)i * 13u) * speed) / 254;
        int eff = speed + gust + env / 64;
        if (eff < 1) eff = 1;
        int len_eff = len + env / 32;
        if (len_eff < 2) len_eff = 2;
        int period = (int)KSO_WIDTH + len_eff + 8;
        uint32_t tf = (now - (uint32_t)(i % 5) * 100u) / 100u;   /* stagger */
        int d = (int)((tf * (uint32_t)eff + (n >> 9)) % (uint32_t)period);
        int x = (int)KSO_WIDTH - d;
        int level = 16;
        if (d < 6) level = ease_out(d * 256 / 6) * 16 / 256;
        else if (d > period - 6)
            level = 16 - ease_in((d - (period - 6)) * 256 / 6) * 16 / 256;
        if (f == 4 && level > 10) level = 10;         /* lull dim */
        for (int k = 0; k < len_eff; k++) {
            int by = y + kso_sin32((uint32_t)(k * 2) + now / 300u +
                                   (uint32_t)i * 5u) / 127;      /* arc */
            dpx(c, x + k, by, level);
        }
        if (eff >= 5) {                                /* fast: second row */
            for (int k = 2; k < len_eff - 2; k++) {
                int by = y + 1 + kso_sin32((uint32_t)(k * 2) + now / 300u +
                                           (uint32_t)i * 5u) / 127;
                dpx(c, x + k, by, level);
            }
        }
    }
}

/* Four dune contour curves breathing near the bottom; amplitude follows
   the gust envelope, periods quantized to 100 ms multiples, layers
   staggered 100 ms apart. */
static void dunes(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int env = gust_env((int)((now % 3000u) / 100u));
    for (int l = 0; l < 4; l++) {
        int yb = 124 - l * 9;
        int amp = 2 + l + env / 64;
        uint32_t per = 100u + (uint32_t)l * 100u;
        uint32_t tl = now - (uint32_t)l * 100u;       /* stagger */
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int y = yb + (kso_sin32(tl / per + (uint32_t)x * 3u +
                                    (uint32_t)l * 9u) * amp) / 64;
            kso_px(c, x, y, true);
        }
    }
}

/* Six vertical speed bars on the right, scaled by wind speed. */
static void speed_bars(kso_canvas_t *c, int wspd) {
    static const uint8_t PROF[6] = { 2, 4, 6, 8, 10, 12 };
    for (int i = 0; i < 6; i++) {
        int h = 2 + PROF[i] * wspd / 10;
        if (h > 36) h = 36;
        kso_fill_rect(c, 46 + i * 3, 72 - h, 2, h, true);
    }
}

static void wpm_digits(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "WIND", true);
    streaks(c, s);
    kso_draw_text_centered(c, 32, 120, "<<<", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 2, "WPM", true);
    wpm_digits(c, 26, 2, s->wpm);
    kso_draw_text(c, 2, 14, "SPD", true);
    speed_bars(c, wind_speed(s));
    dunes(c, s);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
