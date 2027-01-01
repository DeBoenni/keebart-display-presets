// Animation: always
/*
 * PoC 54 — "Dogfight" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. Every frame is stateless and deterministic
 * from the state snapshot; unsigned press-age subtraction is wrap-safe.
 * Original geometric masks evoke space-opera combat without copied sprite art.
 *
 * Left:  hash starfield and a 13x9 four-wing strike fighter weaving through
 *        the lower third. Four 2x3 wingtip bolts fly for 250 ms after a press,
 *        twin exhausts flicker with WPM, and a telemetry readout sits below.
 * Right: three 9x7 ball-cockpit, twin-panel interceptors fly phase-offset
 *        figure-eights. A lead-predicting reticle tracks interceptor one,
 *        deterministic splash sparks mark periodic hits, and WPM sits below.
 *
 * Motion: ease-in on wingtip bolts (accelerate away from the fighter), ease-
 * out on splash sparks (decelerate as they disperse). Hero = press-fired
 * laser volley (anticipation: fighter dips 1px for 100ms before firing;
 * follow-through: bolt tails fade via Bayer dither 100ms after the head).
 * Support = interceptor figure-eights (continuous sine arcs). Texture =
 * starfield twinkle (slow hash blink). All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define DF_LASER_MS       300u
#define DF_LEAD_MS        140u
#define DF_SPLASH_PERIOD 1800u
#define DF_SPLASH_START  1250u
#define DF_SPLASH_MS      400u
#define DF_ANTIC_MS       100u
#define DF_TAIL_MS        100u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* t in [0,256] -> [0,256]: gentle start, fast end (exits/launches). */
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Bayer-dithered vertical bolt segment: opacity 0..16 fades the trail. */
static void dither_vbolt(kso_canvas_t *c, int x, int y, int w, int h, int opacity) {
    if (opacity <= 0) return;
    if (opacity >= 16) { kso_fill_rect(c, x, y, w, h, true); return; }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if ((int)BAYER4[((y + j) & 3) * 4 + ((x + i) & 3)] < opacity)
                kso_px(c, x + i, y + j, true);
}

/* Original 13x9 four-wing strike fighter, row-major MSB-first 1bpp. */
static const uint8_t STRIKE_FIGHTER[18] = {
    0x02, 0x00,   /* ......#...... */
    0x07, 0x00,   /* .....###..... */
    0x87, 0x08,   /* #....###....# */
    0x67, 0x30,   /* .##..###..##. */
    0x37, 0x60,   /* ..##.###.##.. */
    0x67, 0x30,   /* .##..###..##. */
    0x87, 0x08,   /* #....###....# */
    0x07, 0x00,   /* .....###..... */
    0x05, 0x00,   /* .....#.#..... */
};

/* Original 9x7 ball cockpit with hexagonal side panels, MSB-first rows. */
static const uint8_t INTERCEPTOR[14] = {
    0x1C, 0x00,   /* ...###... */
    0x9C, 0x80,   /* #..###..# */
    0xDD, 0x80,   /* ##.###.## */
    0x7F, 0x00,   /* .#######. */
    0xDD, 0x80,   /* ##.###.## */
    0x9C, 0x80,   /* #..###..# */
    0x1C, 0x00,   /* ...###... */
};

/* Fixed hash-placed stars; only their brightness changes with time. */
static void draw_starfield(kso_canvas_t *c, uint32_t now_ms, uint32_t salt) {
    for (uint32_t i = 0u; i < 28u; i++) {
        uint32_t h = (i + salt) * 2654435761u + 97u;
        int x = (int)((h >> 24) & 63u);
        int y = 18 + (int)((h >> 15) % 88u);
        uint32_t blink = (now_ms / 170u + i * 5u + salt) & 7u;

        if (blink >= 5u && (h & 7u) != 0u) continue;
        kso_px(c, x, y, true);
        if ((h & 31u) == 0u) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* Fixed-width telemetry keeps the readout stable as typing speed changes. */
static void draw_wpm(kso_canvas_t *c, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + wpm / 100u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, 120, text, true);
}

/* Four wingtip bolts, clipped below the top HUD so the label stays readable.
 * Motion: 100ms anticipation (bolts pull back 1px), then ease-in launch
 * (accelerate upward), then 100ms follow-through (tail fades via Bayer). */
static void draw_lasers(kso_canvas_t *c, int cx, int cy, uint32_t age) {
    if (age < DF_ANTIC_MS) {
        /* Anticipation: bolt tips pull back 1px for one frame. */
        for (unsigned i = 0u; i < 4u; i++) {
            bool right = (i & 1u) != 0u;
            int tip_x = right ? cx + 6 : cx - 6;
            int tip_y = (i & 2u) != 0u ? cy + 2 : cy - 2;
            kso_px(c, right ? tip_x : tip_x - 1, tip_y - 1, true);
        }
        return;
    }

    uint32_t fly = age - DF_ANTIC_MS;
    if (fly >= DF_LASER_MS + DF_TAIL_MS) return;

    int progress = fly >= DF_LASER_MS
        ? 256
        : (int)(fly * 256u / DF_LASER_MS);
    int travel = (ease_in(progress) * 96) / 256;

    /* Follow-through: tail lags 100ms behind the head. */
    uint32_t tail_fly = fly > DF_TAIL_MS ? fly - DF_TAIL_MS : 0u;
    int tail_p = tail_fly >= DF_LASER_MS
        ? 256 : (int)(tail_fly * 256u / DF_LASER_MS);
    int tail_travel = (ease_in(tail_p) * 96) / 256;

    for (unsigned i = 0u; i < 4u; i++) {
        bool right = (i & 1u) != 0u;
        int tip_x = right ? cx + 6 : cx - 6;
        int tip_y = (i & 2u) != 0u ? cy + 2 : cy - 2;
        int x = right ? tip_x : tip_x - 1;
        int head_y = tip_y - 2 - travel;
        int tail_y = tip_y - 2 - tail_travel;

        /* Bayer fade: the segment behind the head thins out over the tail. */
        int seg_top = head_y < 12 ? 12 : head_y;
        int seg_bot = tail_y < 12 ? 12 : tail_y;
        if (seg_bot > seg_top) {
            int fade = fly >= DF_LASER_MS
                ? 16 - (int)((fly - DF_LASER_MS) * 16u / DF_TAIL_MS)
                : 16;
            dither_vbolt(c, x, seg_top, 2, seg_bot - seg_top, fade);
        }
        if (head_y >= 12) kso_fill_rect(c, x, head_y, 2, 2, true);
    }
}

/* Two hash-flickered exhaust ports; higher WPM adds one pixel of flame. */
static void draw_exhaust(kso_canvas_t *c, int cx, int cy, const kso_state_t *s) {
    uint32_t tick = s->now_ms / 55u;

    for (unsigned port = 0u; port < 2u; port++) {
        int x = port == 0u ? cx - 1 : cx + 1;
        uint32_t h = (tick + port * 19u + s->wpm) * 2654435761u + 97u;
        int len = 2 + (int)((h >> 24) & 3u) + (s->wpm >= 50u ? 1 : 0);

        for (int j = 0; j < len; j++) {
            if (j == len - 1 && ((h >> 8) & 1u) != 0u) continue;
            kso_px(c, x, cy + 5 + j, true);
        }
        if ((h & 3u) == 0u) kso_px(c, x + 1, cy + 5 + len, true);
    }
}

/* Figure-eight: sine on X and double-phase sine on Y, centered per ship. */
static void interceptor_pos(uint32_t now_ms, unsigned index, int *cx, int *cy) {
    uint32_t phase = now_ms / 85u + index * 11u;
    *cx = 32 + kso_sin32(phase) * 22 / 127;
    *cy = 64 + kso_sin32(phase * 2u) * 28 / 127;
}

/* Four open corner brackets and alternating range pips form the reticle. */
static void draw_reticle(kso_canvas_t *c, int cx, int cy, uint32_t now_ms) {
    kso_hline(c, cx - 8, cy - 7, 4, true);
    kso_vline(c, cx - 8, cy - 7, 4, true);
    kso_hline(c, cx + 5, cy - 7, 4, true);
    kso_vline(c, cx + 8, cy - 7, 4, true);
    kso_hline(c, cx - 8, cy + 7, 4, true);
    kso_vline(c, cx - 8, cy + 4, 4, true);
    kso_hline(c, cx + 5, cy + 7, 4, true);
    kso_vline(c, cx + 8, cy + 4, 4, true);

    if (((now_ms / 120u) & 1u) == 0u) {
        kso_px(c, cx, cy - 10, true);
        kso_px(c, cx, cy + 10, true);
    }
}

/* A periodic impact leaves hash-seeded radial sparks at the lead point.
 * Motion: sparks ease-out (fast burst, gentle dispersal) with 100ms follow-
 * through — the outermost sparks linger one frame after the core flash. */
static void draw_splash(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t phase = now_ms % DF_SPLASH_PERIOD;
    if (phase < DF_SPLASH_START || phase >= DF_SPLASH_START + DF_SPLASH_MS + 100u) return;

    uint32_t age = phase - DF_SPLASH_START;
    uint32_t impact_ms = now_ms - age;
    uint32_t seed = (now_ms / DF_SPLASH_PERIOD) * 19u;
    int cx;
    int cy;
    interceptor_pos(impact_ms + DF_LEAD_MS, 0u, &cx, &cy);

    if (age < 70u) kso_fill_circle(c, cx, cy, 2, true);
    for (uint32_t i = 0u; i < 12u; i++) {
        uint32_t h = seed + i * 2654435761u + 97u;
        uint32_t direction = (h >> 24) & 31u;
        uint32_t speed = 7u + ((h >> 16) & 7u);
        /* Ease-out: sparks burst fast then decelerate as they disperse. */
        int p = age >= DF_SPLASH_MS ? 256 : (int)(age * 256u / DF_SPLASH_MS);
        int dist = 1 + (ease_out(p) * (int)speed) / 256;
        int x = cx + kso_sin32(direction) * dist / 127;
        int y = cy + kso_sin32(direction + 8u) * dist / 127;
        /* Follow-through: outer sparks persist 100ms past the core window. */
        bool visible = age < 280u || (((h >> 8) + age / 40u) & 1u) == 0u;
        if (age >= DF_SPLASH_MS && (i & 1u) != 0u) visible = false;

        if (!visible) continue;
        kso_px(c, x, y, true);
        if (age < 140u) kso_px(c, x + 1, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms / 95u;
    int cx = 32 + kso_sin32(phase) * 19 / 127;
    int cy = 95 + kso_sin32(phase * 2u + 5u) * 4 / 127;
    uint32_t press_age = s->now_ms - s->last_press_ms;

    /* Anticipation: fighter dips 1px during the 100ms pre-fire window. */
    if (press_age < DF_ANTIC_MS && s->last_press_ms != 0u) cy += 1;

    draw_starfield(c, s->now_ms, 0u);
    if (press_age < DF_LASER_MS + DF_ANTIC_MS + DF_TAIL_MS &&
        s->last_press_ms != 0u) draw_lasers(c, cx, cy, press_age);
    draw_exhaust(c, cx, cy, s);
    kso_blit_mask(c, cx - 6, cy - 4, 13, 9, STRIKE_FIGHTER, true);

    kso_draw_text_centered(c, 32, 2, "DOGFIGHT", true);
    draw_wpm(c, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    draw_starfield(c, s->now_ms, 37u);
    draw_splash(c, s->now_ms);

    for (unsigned i = 0u; i < 3u; i++) {
        int cx;
        int cy;
        uint32_t h;
        interceptor_pos(s->now_ms, i, &cx, &cy);
        kso_blit_mask(c, cx - 4, cy - 3, 9, 7, INTERCEPTOR, true);

        h = (s->now_ms / 70u + i * 13u) * 2654435761u + 97u;
        kso_vline(c, cx, cy + 4, 1 + (int)((h >> 24) & 1u), true);
    }

    int target_x;
    int target_y;
    interceptor_pos(s->now_ms + DF_LEAD_MS, 0u, &target_x, &target_y);
    draw_reticle(c, target_x, target_y, s->now_ms);

    uint32_t phase = s->now_ms % DF_SPLASH_PERIOD;
    bool lock = phase >= DF_SPLASH_START - 50u &&
                phase < DF_SPLASH_START + DF_SPLASH_MS;
    kso_draw_text_centered(c, 32, 2, "INTERCEPT", true);
    kso_draw_text_centered(c, 32, 110, lock ? "LOCK" : "TRACK", true);
    draw_wpm(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
