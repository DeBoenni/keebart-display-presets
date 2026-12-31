// Animation: balanced
/*
 * PoC 303 — "Lightning Flash" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: one storm per half, both read off the same clock. A flash
 * fires when now_ms lands inside the first 150 ms of a cycle, so the panel
 * brightens for a moment and the weather reads as lightning rather than as a
 * static cloud. Everything else is integer geometry: circles, stadium outlines,
 * zigzags and short streaks, keyed by hashed shape indices.
 *
 * Left:  filled five-circle cloud bank, rain streaks, a zigzag bolt reaching the
 *        ground, flash frame plus sky sparks, WPM digits.
 * Right: outlined three-stadium cloud, crooked bolt, dashed side frame, spark
 *        bursts on a slower period, WPM digits, marquee layer box.
 */
#include "oled_canvas.h"

#define FLASH_WINDOW 150u
#define FLASH_PERIOD 3600u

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

/* The flash owns the first 150 ms of every 3.6 s; the rest of the cycle is calm. */
static bool flash_on(uint32_t t) {
    return (t % FLASH_PERIOD) < FLASH_WINDOW;
}

/* Filled cloud bank: five overlapping circles, so the silhouette has no gap. */
static void cloud_bank(kso_canvas_t *c, int x0, int y0) {
    kso_fill_circle(c, x0 + 8, y0 + 6, 6, true);
    kso_fill_circle(c, x0 + 22, y0 + 2, 7, true);
    kso_fill_circle(c, x0 + 38, y0 + 7, 6, true);
    kso_fill_circle(c, x0 + 20, y0 + 15, 5, true);
    kso_fill_circle(c, x0 + 36, y0 + 16, 5, true);
}

/* Outlined cloud: three stadium outlines stacked into one silhouette. */
static void stadium_cloud(kso_canvas_t *c, int x0, int y0) {
    kso_round_rect(c, x0, y0 + 6, 26, 12, 5, true);
    kso_round_rect(c, x0 + 14, y0, 32, 13, 6, true);
    kso_round_rect(c, x0 + 6, y0 + 15, 32, 11, 5, true);
}

/* Rain: one hashed column and period per streak, phase wrapped inside the band
   the caller reserved, so the motion never accumulates state. */
static void rain_streaks(kso_canvas_t *c, uint32_t t, int count, int y_top, int y_bot) {
    int span = y_bot - y_top + 1;
    if (span < 1) span = 1;
    for (int i = 0; i < count; i++) {
        uint32_t h = hash32((uint32_t)i * 2654435761u + 3u);
        int x = 3 + (int)(h % 58u);
        uint32_t per = 14u + (h >> 24) % 9u;
        int y = y_top + (int)((t / per + (h >> 8) % 40u) % (uint32_t)span);
        kso_line(c, x, y, x - 1, y + 3, true);
    }
}

/* Zigzag strike: five segments whose sideways sway is hashed from the shape
   index, so the bolt re-forms instead of standing still. */
static void bolt(kso_canvas_t *c, int x0, int top, int bottom, uint32_t shape) {
    int px = x0;
    int py = top;
    for (int i = 1; i <= 5; i++) {
        int ny = top + (bottom - top) * i / 5;
        int sway = (int)(hash32(shape * 31u + (uint32_t)i) % 13u) - 6;
        int nx = x0 + sway;
        kso_line(c, px, py, nx, ny, true);
        px = nx;
        py = ny;
    }
}

/* Sky sparks: short ticks thrown across the sky only while the flash is lit. */
static void sky_sparks(kso_canvas_t *c, uint32_t t) {
    for (int i = 0; i < 8; i++) {
        uint32_t h = hash32((uint32_t)i * 733u + (t / FLASH_WINDOW) * 17u);
        int x = 4 + (int)(h % 54u);
        int y = 4 + (int)((h >> 8) % 26u);
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
    }
}

/* Dashed side frame: a four pixel dash every eight rows, sliding downward. */
static void dashed_frame(kso_canvas_t *c, uint32_t t) {
    int slide = (int)((t / 240u) % 8u);
    for (int y = -8; y < (int)KSO_HEIGHT; y += 8) {
        kso_vline(c, 1, y + slide, 4, true);
        kso_vline(c, 62, y + slide, 4, true);
    }
}

/* Spark bursts: one dot per hashed angle on a small ring that opens and closes
   on its own period, so the right half strobes out of step with the flash. */
static void bursts(kso_canvas_t *c, uint32_t t) {
    uint32_t shape = t / 520u;
    for (int i = 0; i < 12; i++) {
        uint32_t h = hash32((uint32_t)i * 4111u + shape * 29u);
        int cx = 8 + (int)(h % 48u);
        int cy = 46 + (int)((h >> 9) % 26u);
        int r = 1 + (int)((h >> 17) % 3u);
        int ang = (int)((h >> 20) & 31u);
        int dx = kso_sin32((uint32_t)ang);
        int dy = kso_sin32((uint32_t)ang + 8u);   /* cos is sin a quarter off */
        kso_px(c, cx + dx * r / 127, cy + dy * r / 127, true);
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

    wpm_digits(c, s, 2);
    cloud_bank(c, 4, 14);
    rain_streaks(c, t, 18, 38, 100);
    bolt(c, 30, 36, 110, t / 620u);
    kso_hline(c, 0, 112, (int)KSO_WIDTH, true);
    if (flash_on(t)) {
        kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);
        sky_sparks(c, t);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    stadium_cloud(c, 8, 12);
    bolt(c, 34, 38, 100, t / 700u + 5u);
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
