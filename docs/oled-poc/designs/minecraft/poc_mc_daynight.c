// Animation: balanced
/*
 * PoC 959 — "Day Night Cycle"
 *
 * Balanced mode: ~10 fps while active, throttled when idle. Stateless: the
 * 60 s cycle, the clock hands and the star twinkle are pure now_ms math.
 *
 * Left:  overworld hills silhouette with the sun arcing across the day sky,
 *        then the crescent moon and twinkling stars at night.
 * Right: an analog clock dial tracking the 60 s cycle, a cycle progress
 *        bar, and a DAY n counter where n is the total keypress count.
 *
 * Motion (kso_motion.h): sun and moon ride a circular arc (cosine x + sine
 *        y on one phase) instead of a linear x sweep, rise from behind the
 *        hills with ease-out and sink with ease-in so the day/night
 *        hand-off stays hidden below the ridgeline; stars pop in one per
 *        100 ms frame at nightfall (stagger) and set in reverse order at
 *        dawn, then twinkle via Bayer-dithered density fades (kmo_dither_px)
 *        instead of random hard on/off blinks. Clock hands and the progress
 *        bar stay linear by design.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define DN_CYCLE 60000u
#define DN_HALF 30000u

static uint32_t dn_hash(uint32_t a) {
    return (a * 2654435761u + 97u) >> 24;
}

static void dn_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* Two layered hill ridges filling the bottom of the left half. */
static void dn_hills(kso_canvas_t *c) {
    for (int x = 0; x < 64; x++) {
        int y1 = 100 + kso_sin32((uint32_t)x / 3u + 5u) * 4 / 127;
        kso_vline(c, x, y1, 128 - y1, true);
        int y2 = 112 + kso_sin32((uint32_t)x / 4u + 13u) * 5 / 127;
        kso_vline(c, x, y2, 128 - y2, false);
        kso_px(c, x, y2, true);
    }
}

/* Sun by day, crescent moon plus stars by night; both ride a circular arc
 * over 30 s (cosine x + sine y on one shared phase) instead of a linear x
 * sweep. Each rises from behind the hills with ease-out and sinks back with
 * ease-in, so the day/night hand-off happens hidden below the ridgeline.
 * Stars pop in one per 100 ms frame at nightfall (stagger) and set in
 * reverse order at dawn. */
static void dn_sky(kso_canvas_t *c, uint32_t now) {
    uint32_t ph = now % DN_CYCLE;
    if (ph < DN_HALF) {
        uint32_t arc = ph * 16u / DN_HALF;
        int x = 32 - kso_sin32(arc + 8u) * 28 / 127;
        int y = 98 - kso_sin32(arc) * 72 / 127;
        if (ph < 500u) y += (1000 - kmo_ease_out(ph, 500u)) * 30 / 1000;
        if (ph > DN_HALF - 500u) y += kmo_ease_in(ph - (DN_HALF - 500u), 500u) * 30 / 1000;
        kso_fill_circle(c, x, y, 6, true);
        kso_fill_circle(c, x, y, 4, false);
        kso_fill_circle(c, x, y, 2, true);
    } else {
        uint32_t np = ph - DN_HALF;
        uint32_t arc = np * 16u / DN_HALF;
        int x = 32 - kso_sin32(arc + 8u) * 28 / 127;
        int y = 98 - kso_sin32(arc) * 72 / 127;
        if (np < 500u) y += (1000 - kmo_ease_out(np, 500u)) * 30 / 1000;
        if (np > DN_HALF - 500u) y += kmo_ease_in(np - (DN_HALF - 500u), 500u) * 30 / 1000;
        kso_fill_circle(c, x, y, 6, true);
        kso_fill_circle(c, x + 3, y - 2, 5, false);
        for (uint32_t i = 0; i < 26u; i++) {
            if (np < i * 100u) continue;                    /* staggered rise */
            if (np >= DN_HALF - (25u - i) * 100u) continue; /* staggered set */
            uint32_t h = dn_hash(i * 11u + 3u);
            int sx = (int)(h % 64u);
            int sy = 8 + (int)((h >> 8u) % 66u);
            /* Bayer-dithered twinkle: per-star density ramp 16->0->16
               (100 ms steps) instead of a random hard on/off blink. */
            uint32_t tw = (now / 100u + i * 7u) % 32u;
            int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
            kmo_dither_px(c, sx, sy, lvl);
        }
    }
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, ph < DN_HALF ? "DAY" : "NIGHT", true);
}

static void dn_render_left(kso_canvas_t *c, const kso_state_t *s) {
    dn_sky(c, s->now_ms);
    dn_hills(c);
}

static void dn_hand(kso_canvas_t *c, int cx, int cy, uint32_t phase, int len) {
    int x = cx + kso_sin32(phase) * len / 127;
    int y = cy - kso_sin32(phase + 8u) * len / 127;
    kso_line(c, cx, cy, x, y, true);
}

static void dn_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t ph = now % DN_CYCLE;
    int cx = 32, cy = 48, r = 22;

    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_circle(c, cx, cy, r - 1, false);
    for (uint32_t k = 0; k < 12u; k++) {
        uint32_t p = k * 32u / 12u;
        int tx = cx + kso_sin32(p) * (r - 4) / 127;
        int ty = cy - kso_sin32(p + 8u) * (r - 4) / 127;
        kso_px(c, tx, ty, true);
        kso_px(c, tx, ty + 1, true);
    }
    /* hour hand: one dial turn per 60 s cycle; minute/second from wall time */
    dn_hand(c, cx, cy, ph * 32u / DN_CYCLE, 9);
    dn_hand(c, cx, cy, (now / 1000u) * 32u / 60u, 14);
    dn_hand(c, cx, cy, ph * 32u / DN_CYCLE, 18);
    kso_px(c, cx, cy, true);

    kso_draw_text(c, 2, 80, "DAY", true);
    dn_draw_u32(c, 26, 80, s->left_presses + s->right_presses);
    kso_draw_text_centered(c, 32, 92, ph < DN_HALF ? "DAYTIME" : "NIGHT", true);

    /* 60 s cycle progress bar */
    kso_rect(c, 0, 108, 64, 8, true);
    kso_fill_rect(c, 1, 109, (int)(ph * 62u / DN_CYCLE), 6, true);

    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "CLOCK", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) dn_render_left(c, s);
    else dn_render_right(c, s);
}
