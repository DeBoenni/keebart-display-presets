// Animation: balanced
/*
 * PoC 951 — "Redstone Pulse"
 * Left: deepslate brick wall with embedded redstone ore whose glow radius
 * follows press recency plus wpm and pulses over time, flashing hard on fresh
 * keypresses.
 * Right: vertical signal-strength meter tied to wpm with a traveling pulse
 * notch, a numeric POWER readout and a sparkle field.
 *
 * Motion: press flash decays with ease-out instead of a hard cutoff; per-ore
 * phase offsets stagger the glow pulse across the wall; sine/blink periods
 * quantized to 100 ms frames. The sparkle fields twinkle and the low-signal
 * meter line breathes through the 4x4 Bayer matrix (kmo_dither_px /
 * kmo_dither_hline / kmo_fade_*_level) instead of hard on/off blinks.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t rs_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static void rs_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Filled diamond (rotated square) centered at cx,cy with half-width r. */
static void rs_gem(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        int ad = dy < 0 ? -dy : dy;
        int w = r - ad;
        if (w < 0) w = 0;
        kso_hline(c, cx - w, cy + dy, 2 * w + 1, on);
    }
}

static bool rs_is_ore(int row, int b) {
    return (rs_hash((uint32_t)(row * 7 + b + 2u)) % 6u) == 0u;
}

static int rs_brick_x(int row, int b) {
    return ((row & 1) ? 8 : 0) + b * 16 + 8;
}

/* Deepslate bricks: 16x8 rows, alternate rows offset by half a brick. */
static void rs_wall(kso_canvas_t *c) {
    for (int y = 0; y <= 128; y += 8) kso_hline(c, 0, y, 64, true);
    for (int row = 0; row < 16; row++) {
        int off = (row & 1) * 8;
        for (int x = off; x < 64; x += 16) kso_vline(c, x, row * 8, 8, true);
    }
    for (int row = 0; row < 16; row++) {
        for (int b = 0; b < 4; b++) {
            uint32_t h = rs_hash((uint32_t)(row * 4 + b + 9u));
            int x = rs_brick_x(row, b) - 6 + (int)(h % 11u);
            int y = row * 8 + 1 + (int)((h >> 8) % 6u);
            kso_px(c, x, y, true);
        }
    }
}

static void rs_sparkles(kso_canvas_t *c, const kso_state_t *s, uint32_t seed, int count,
                        int y0, int y1) {
    for (int i = 0; i < count; i++) {
        uint32_t h = rs_hash((uint32_t)i * 2u + seed);
        int x = 2 + (int)(h % 60u);
        int y = y0 + (int)((h >> 8) % (uint32_t)(y1 - y0));
        /* Bayer-dithered twinkle (was a hard on/off blink) */
        uint32_t tw = (s->now_ms / 100u + h) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
        kmo_dither_px(c, x + 1, y, lvl);
        kmo_dither_px(c, x, y + 1, lvl);
    }
}

static void rs_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t delta = s->now_ms - s->last_press_ms;
    uint32_t d = delta > 4000u ? 4000u : delta;
    /* light radius from recency: 10 when just pressed, 1 when long idle */
    int r = (int)(3600u / (400u + d)) + 1;
    r += (int)(s->wpm / 20u); /* brighter with wpm */
    /* press flash decays smoothly (ease-out) instead of cutting off */
    if (delta < 400u) r += (4000 - 4 * kmo_ease_out(delta, 400u)) / 1000;
    r += kso_sin32(s->now_ms / 100u) * 2 / 127; /* pulse */
    if (r < 1) r = 1;
    if (r > 11) r = 11;

    rs_wall(c);

    for (int row = 0; row < 16; row++) {
        for (int b = 0; b < 4; b++) {
            if (!rs_is_ore(row, b)) continue;
            int cx = rs_brick_x(row, b);
            int cy = row * 8 + 4;
            /* per-ore phase offset staggers the pulse across the wall */
            uint32_t ph = rs_hash((uint32_t)(row * 4 + b + 1u)) % 32u;
            int rr = r + kso_sin32(s->now_ms / 100u + ph) / 127;
            if (rr < 1) rr = 1;
            if (rr > 11) rr = 11;
            /* glow ring under the crystal cluster */
            kso_fill_circle(c, cx, cy, rr, true);
            if (delta >= 400u && rr > 2) kso_fill_circle(c, cx, cy, rr - 1, false);
            /* redstone crystal cluster */
            int core = 1 + (int)(s->wpm / 44u);
            rs_gem(c, cx - 4, cy + 1, 2, true);
            rs_gem(c, cx + 4, cy + 1, 2, true);
            rs_gem(c, cx, cy - 2, core + 1, true);
            rs_gem(c, cx, cy - 2, core - 1 > 0 ? core - 1 : 0, false);
            kso_px(c, cx, cy - 2, true);
        }
    }

    rs_sparkles(c, s, 29u, 8, 0, 110);

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "DEEPSLATE REDSTONE ORE DEEPSLATE REDSTONE ORE DEEPSLATE", s->now_ms, true);
}

static void rs_render_right(kso_canvas_t *c, const kso_state_t *s) {
    int level = s->wpm > 100u ? 100 : (int)s->wpm;

    kso_draw_text_centered(c, 32, 2, "POWER", true);
    kso_hline(c, 0, 10, 64, true);

    /* vertical signal meter tied to wpm, pulsing over time */
    kso_rect(c, 6, 20, 14, 88, true);
    int h = level * 86 / 100 + kso_sin32(s->now_ms / 100u) * 3 / 127;
    if (h < 0) h = 0;
    if (h > 86) h = 86;
    if (h > 0) kso_fill_rect(c, 7, 107 - h, 12, h, true);
    if (h > 2) {
        /* traveling notch riding the fill level */
        int dy = 107 - h + (int)((s->now_ms / 100u) % (uint32_t)h);
        kso_hline(c, 7, dy, 12, false);
    } else {
        /* low-signal line breathes through the Bayer matrix (800 ms cycle)
           instead of a hard on/off blink */
        uint32_t bt = s->now_ms % 800u;
        int lvl = bt < 400u ? kmo_fade_in_level(bt, 400u)
                            : kmo_fade_out_level(bt - 400u, 400u);
        kmo_dither_hline(c, 7, 106, 12, lvl);
    }

    kso_draw_text(c, 26, 24, "SIG", true);
    rs_draw_u32(c, 26, 34, s->wpm);
    kso_draw_text(c, 26, 50, "LVL", true);
    rs_draw_u32(c, 26, 60, (uint32_t)level);

    rs_sparkles(c, s, 19u, 10, 76, 108);

    kso_fill_rect(c, 0, 113, 64, 15, false);
    kso_hline(c, 0, 113, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 116,
        "REDSTONE SIGNAL REDSTONE SIGNAL REDSTONE SIGNAL REDSTONE", s->now_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) rs_render_left(c, s);
    else rs_render_right(c, s);
}
