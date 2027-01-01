// Animation: always
/*
 * PoC 975 — "Falling Sand"
 *
 * Always mode: 10 fps while awake. Fully stateless — every grain and pile
 * pixel is a pure function of now_ms, so grains pour forever and the pile
 * profile breathes without any retained state.
 *
 * Left:  a 64-wide cell grid with dotted cell corners where hashed sand
 *        grains pour from a hopper and land on a slowly shifting dune pile.
 * Right: the pile drawn as a cross-section bar chart with a live SAND grain
 *        count and a WPM readout in the footer.
 *
 * Motion: grains accelerate into the fall with ease-in (gravity: slow release
 * from the spout, fast impact) and bow sideways on a half-sine arc that
 * returns to zero at landing, alternating direction per grain. The pile
 * swell, speckle and bar chart keep their ambient sine drift (restraint).
 * Grains fade in at the spout and the landing splash dissolves through the
 * 4x4 Bayer matrix (kmo_dither_px) instead of popping on and off.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define SD_TOP 22
#define SD_BOT 117
#define SD_GRAINS 18u

static uint32_t sd_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Pile height in pixels above the field floor for 2-px column c. */
static int sd_pile_h(int c, uint32_t now_ms) {
    int base = 14 + (int)(sd_hash((uint32_t)c) % 12u);
    int dome = (c * (31 - c)) / 28;
    int wave = kso_sin32(now_ms / 900u + (uint32_t)c * 3u) * 3 / 127;
    wave += kso_sin32(now_ms / 533u + (uint32_t)c * 7u) * 2 / 127;
    int h = base + dome + wave;
    if (h < 5) h = 5;
    if (h > 46) h = 46;
    return h;
}

/* Y of the pile surface at pixel column x. */
static int sd_surface_y(int x, uint32_t now_ms) {
    return SD_BOT - sd_pile_h(x / 2, now_ms);
}

/* Grain i falls from the top and sinks into the pile; q is 0..999. */
static void sd_grain(uint32_t i, uint32_t now_ms, int *x, int *y, uint32_t *q) {
    uint32_t h = sd_hash(i * 2u + 1u);
    uint32_t period = 2600u + ((h >> 8u) % 5u) * 700u;
    uint32_t age = (now_ms + (h >> 13u) % period) % period;
    *q = age * 1000u / period;
    *x = 2 + (int)(h % 60u);
    int top = sd_surface_y(*x, now_ms);
    if (*q < 850u) {
        /* Gravity ease-in plus a half-sine arc off the spout (alternating
           direction per grain); the arc is back to 0 px at landing. */
        uint32_t f = *q * 1000u / 850u;
        *y = SD_TOP + kmo_ease_in(f, 1000u) * (top - SD_TOP) / 1000;
        int arc = kso_sin32(f * 16u / 1000u) * 2 / 127;
        *x += ((h & 0x80u) != 0u) ? arc : -arc;
    } else {
        *y = top - (int)((*q - 850u) / 50u);
    }
}

static uint32_t sd_airborne(uint32_t now_ms) {
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < SD_GRAINS; i++) {
        int x, y;
        uint32_t q;
        sd_grain(i, now_ms, &x, &y, &q);
        if (q < 850u) n++;
    }
    return n;
}

static void sd_header(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void sd_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void sd_field(kso_canvas_t *c) {
    kso_rect(c, 0, SD_TOP - 1, 64, SD_BOT - SD_TOP + 2, true);
    for (int x = 4; x < 64; x += 8) {
        for (int y = SD_TOP + 3; y <= SD_BOT; y += 8) {
            kso_px(c, x, y, true);
        }
    }
    /* hopper pouring at the top center */
    kso_hline(c, 26, SD_TOP + 1, 12, true);
    kso_line(c, 26, SD_TOP + 1, 30, SD_TOP + 6, true);
    kso_line(c, 37, SD_TOP + 1, 33, SD_TOP + 6, true);
    kso_vline(c, 31, SD_TOP + 6, 3, true);
    kso_vline(c, 32, SD_TOP + 6, 3, true);
}

static void sd_pile(kso_canvas_t *c, uint32_t now_ms) {
    for (int x = 0; x < 64; x++) {
        int top = sd_surface_y(x, now_ms);
        kso_vline(c, x, top, SD_BOT - top + 1, true);
    }
    /* speckle the fill so the pile reads as grains, not a solid block */
    for (int x = 0; x < 64; x++) {
        int top = sd_surface_y(x, now_ms);
        for (int y = top + 1; y <= SD_BOT; y++) {
            if ((sd_hash((uint32_t)(x * 131 + y)) & 7u) == 0u) {
                kso_px(c, x, y, false);
            }
        }
    }
}

static void sd_grains(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < SD_GRAINS; i++) {
        int x, y;
        uint32_t q;
        sd_grain(i, now_ms, &x, &y, &q);
        if (q < 850u) {
            /* grains fade in through the Bayer matrix at the spout, then
               stay solid through the fall */
            int lvl = q < 100u ? (int)(q * 16u / 100u) : 16;
            kmo_dither_px(c, x, y, lvl);
            kmo_dither_px(c, x + 1, y, lvl);
            kmo_dither_px(c, x, y + 1, lvl);
            if ((q & 1u) == 0u) kmo_dither_px(c, x + 1, y + 1, lvl);
        } else if (q < 950u) {
            int top = sd_surface_y(x, now_ms);
            /* landing splash dissolves through the Bayer matrix */
            int lvl = (int)((950u - q) * 16u / 100u);
            kmo_dither_px(c, x, top - 1, lvl);
            kmo_dither_px(c, x + 1, top - 1, lvl);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    sd_header(c, s, "SAND");
    sd_field(c);
    sd_pile(c, s->now_ms);
    sd_grains(c, s->now_ms);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    sd_draw_u32(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    sd_header(c, s, "PILE");
    /* cross-section: one 2-px bar per column, baseline at y=109 */
    kso_hline(c, 0, 23, 64, true);
    for (int col = 0; col < 32; col++) {
        int h = sd_pile_h(col, s->now_ms);
        kso_fill_rect(c, col * 2, 108 - h, 2, h + 1, true);
        if ((sd_hash((uint32_t)col * 17u + 5u) & 3u) == 0u) {
            kso_px(c, col * 2 + 1, 108 - h, true);
        }
    }
    kso_hline(c, 0, 109, 64, true);
    kso_vline(c, 0, 23, 87, true);
    kso_vline(c, 63, 23, 87, true);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "SAND", true);
    sd_draw_u32(c, 28, 120, sd_airborne(s->now_ms));
    kso_draw_text(c, 44, 120, "/", true);
    sd_draw_u32(c, 50, 120, SD_GRAINS);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
