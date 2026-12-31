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
 */
#include "oled_canvas.h"

#define DF_LASER_MS       250u
#define DF_LEAD_MS        140u
#define DF_SPLASH_PERIOD 1800u
#define DF_SPLASH_START  1250u
#define DF_SPLASH_MS      400u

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

/* Four wingtip bolts, clipped below the top HUD so the label stays readable. */
static void draw_lasers(kso_canvas_t *c, int cx, int cy, uint32_t age) {
    int travel = (int)(age * 96u / DF_LASER_MS);

    for (unsigned i = 0u; i < 4u; i++) {
        bool right = (i & 1u) != 0u;
        int tip_x = right ? cx + 6 : cx - 6;
        int tip_y = (i & 2u) != 0u ? cy + 2 : cy - 2;
        int x = right ? tip_x : tip_x - 1;
        int y = tip_y - 2 - travel;
        int h = 3;

        if (y < 12) {
            h -= 12 - y;
            y = 12;
        }
        if (h > 0) kso_fill_rect(c, x, y, 2, h, true);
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

/* A periodic impact leaves hash-seeded radial sparks at the lead point. */
static void draw_splash(kso_canvas_t *c, uint32_t now_ms) {
    uint32_t phase = now_ms % DF_SPLASH_PERIOD;
    if (phase < DF_SPLASH_START || phase >= DF_SPLASH_START + DF_SPLASH_MS) return;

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
        int dist = 1 + (int)(age * speed / DF_SPLASH_MS);
        int x = cx + kso_sin32(direction) * dist / 127;
        int y = cy + kso_sin32(direction + 8u) * dist / 127;
        bool visible = age < 280u || (((h >> 8) + age / 40u) & 1u) == 0u;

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

    draw_starfield(c, s->now_ms, 0u);
    if (press_age < DF_LASER_MS) draw_lasers(c, cx, cy, press_age);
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
