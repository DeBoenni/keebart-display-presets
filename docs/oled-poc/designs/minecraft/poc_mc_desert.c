// Animation: balanced
/*
 * PoC 962 — "Desert Mirage".
 *
 * Left: a ribbed cactus and a banded sun over wavy sand; heat-mirage lines
 *       shimmer above the ground while a tumbleweed rolls across on a cycle.
 * Right: a stepped pyramid silhouette beside a vertical HEAT gauge whose
 *        fill level follows wpm.
 *
 * Motion pass: the tumbleweed crosses ease-in-out (catches the wind,
 *       rolls, slows at the far side) and each ground contact leaves
 *       ease-out dust puffs that linger 300 ms (follow-through). The
 *       mirage shimmer stays ambient; sun and cactus stay static anchors.
 *       The apex beacon and the dust puffs fade through the 4x4 Bayer
 *       matrix (kmo_dither_px / kmo_fade_*_level) instead of hard on/off
 *       blinks, so the beacon breathes and the puffs dissolve.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define DS_TUMBLE_MS 9000u

static uint32_t ds_hash(uint32_t i) {
    return (i * 2654435761u + 211u) >> 24;
}

static void ds_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Filled sun with horizontal bands carved out. */
static void ds_sun(kso_canvas_t *c, int cx, int cy, int r) {
    kso_fill_circle(c, cx, cy, r, true);
    for (int dy = -r + 1; dy <= r - 1; dy += 5) {
        int hw = 0;
        while ((hw + 1) * (hw + 1) + dy * dy <= r * r) hw++;
        kso_hline(c, cx - hw, cy + dy, 2 * hw + 1, false);
    }
}

/* Blocky cactus with two arms and carved ribs. */
static void ds_cactus(kso_canvas_t *c, int x, int base_y) {
    kso_fill_rect(c, x, base_y - 32, 6, 32, true);
    kso_fill_circle(c, x + 3, base_y - 32, 3, true);
    kso_fill_rect(c, x - 6, base_y - 22, 6, 4, true);
    kso_fill_rect(c, x - 6, base_y - 30, 4, 10, true);
    kso_fill_rect(c, x + 6, base_y - 26, 6, 4, true);
    kso_fill_rect(c, x + 8, base_y - 34, 4, 10, true);
    kso_vline(c, x + 2, base_y - 30, 28, false);
    kso_vline(c, x + 4, base_y - 30, 28, false);
}

/* Shimmering wavy lines above the sand. */
static void ds_mirage(kso_canvas_t *c, uint32_t now) {
    for (int k = 0; k < 3; k++) {
        int y = 90 + k * 4;
        for (int x = 26; x < 62; x++) {
            int yy = y + kso_sin32((uint32_t)x * 3u + now / 40u + (uint32_t)k * 9u) * 2 / 127;
            kso_px(c, x, yy, true);
        }
    }
}

/* Ring with rotating spokes, rolling right-to-left on a bounce. */
static void ds_tumbleweed(kso_canvas_t *c, uint32_t now) {
    uint32_t t = now % DS_TUMBLE_MS;
    /* Ease-in-out crossing: catches the wind, rolls, slows at the far side. */
    int x = 66 - kmo_ease_in_out_long(t, DS_TUMBLE_MS) * 76 / 1000;
    uint32_t ph = t * 64u / DS_TUMBLE_MS;
    int s = kso_sin32(ph);
    if (s < 0) s = -s;
    int y = 102 - s * 6 / 127;
    /* Follow-through: dust puffs ease out and linger 300 ms after each
     * ground contact (sin32 zero crossings at ph % 16 == 0). */
    uint32_t since = (ph & 15u) * (DS_TUMBLE_MS / 64u);
    if (since < 300u) {
        int d = 1 + kmo_ease_out(since, 300u) * 3 / 1000;
        /* puffs dissolve through the Bayer matrix over their 300 ms life
           instead of popping off in one frame */
        int lvl = kmo_fade_out_level(since, 300u);
        kmo_dither_px(c, x - 6 - d, 105, lvl);
        kmo_dither_px(c, x + 6 + d, 105, lvl);
    }
    kso_fill_circle(c, x, y, 5, true);
    kso_fill_circle(c, x, y, 3, false);
    uint32_t rot = now / 90u;
    for (int a = 0; a < 8; a++) {
        uint32_t ang = (uint32_t)a * 4u + rot;
        int dx = kso_sin32(ang) * 5 / 127;
        int dy = kso_sin32(ang + 8u) * 5 / 127;
        kso_line(c, x, y, x + dx, y + dy, true);
    }
}

static void ds_render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text(c, 2, 2, "DESERT", true);
    ds_sun(c, 46, 24, 13);
    ds_cactus(c, 14, 106);
    for (int x = 0; x < 64; x++) {
        int y = 106 + kso_sin32((uint32_t)x / 3u + 7u) * 2 / 127;
        kso_px(c, x, y, true);
        if ((ds_hash((uint32_t)x) & 7u) == 0u) {
            kso_px(c, x, y + 2 + (int)(ds_hash((uint32_t)x + 9u) & 1u), true);
        }
    }
    ds_mirage(c, s->now_ms);
    ds_tumbleweed(c, s->now_ms);
}

static void ds_render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Stepped pyramid silhouette. */
    kso_line(c, 22, 46, 0, 116, true);
    kso_line(c, 22, 46, 44, 116, true);
    kso_hline(c, 0, 116, 45, true);
    for (int k = 1; k <= 4; k++) {
        int y = 116 - k * 14;
        int hw = (116 - y) * 22 / 70;
        kso_hline(c, 22 - hw, y, 2 * hw + 1, true);
    }

    /* HEAT gauge: outline, tick marks and a wpm-driven fill. */
    kso_draw_text(c, 48, 18, "HEAT", true);
    kso_rect(c, 50, 30, 12, 80, true);
    for (int k = 0; k < 4; k++) kso_hline(c, 47, 30 + 20 * k, 3, true);
    int h = (int)s->wpm * 76 / 255;
    if (h > 0) kso_fill_rect(c, 52, 108 - h, 8, h, true);
    ds_draw_u32(c, 50, 114, s->wpm);

    /* Apex beacon: Bayer-dithered fade pulse (800 ms cycle) instead of a
       hard on/off blink; heat shimmer over the sand stays ambient. */
    uint32_t bt = s->now_ms % 800u;
    int lvl = bt < 400u ? kmo_fade_in_level(bt, 400u)
                        : kmo_fade_out_level(bt - 400u, 400u);
    kmo_dither_px(c, 22, 44, lvl);
    for (int k = 0; k < 2; k++) {
        int y = 100 + k * 5;
        for (int x = 2; x < 44; x++) {
            int yy = y + kso_sin32((uint32_t)x * 3u + s->now_ms / 40u + (uint32_t)k * 13u) * 2 / 127;
            kso_px(c, x, yy, true);
        }
    }
    for (int x = 0; x < 64; x++) {
        int y = 122 + kso_sin32((uint32_t)x / 3u + s->now_ms / 300u) / 127;
        kso_px(c, x, y, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) ds_render_left(c, s);
    else ds_render_right(c, s);
}
