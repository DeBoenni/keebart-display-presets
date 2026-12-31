// Animation: balanced
/*
 * PoC 963 — "Ocean Depths".
 *
 * Left: a bobbing surface wave with dithered light rays, a blocky fish
 *       crossing among rising bubbles; a fresh keypress makes it lunge
 *       for a bite and splash at the surface.
 * Right: a depth meter cycling with time plus a shimmering
 *        prismarine-style light beam reaching down to the depth marker.
 */
#include "oled_canvas.h"

#define OC_FISH_MS 8000u
#define OC_BITE_MS 900u

static uint32_t oc_hash(uint32_t i) {
    return (i * 2654435761u + 331u) >> 24;
}

static void oc_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

static int oc_surf_y(int x, uint32_t now) {
    return 24 + kso_sin32((uint32_t)x / 2u + now / 130u) * 3 / 127
              + kso_sin32((uint32_t)x / 5u + 40u + now / 260u) * 2 / 127;
}

/* Blocky fish facing right: filled body, triangle tail, carved eye, fin. */
static void oc_fish(kso_canvas_t *c, int fx, int fy) {
    kso_fill_rect(c, fx, fy - 3, 11, 6, true);
    kso_line(c, fx + 11, fy, fx + 15, fy - 4, true);
    kso_line(c, fx + 11, fy, fx + 15, fy + 4, true);
    kso_px(c, fx + 2, fy - 1, false);
    kso_px(c, fx + 5, fy - 4, true);
}

static void oc_render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Surface wave line with whitecaps. */
    for (int x = 0; x < 64; x++) {
        int y = oc_surf_y(x, s->now_ms);
        kso_px(c, x, y, true);
        if (kso_sin32((uint32_t)x / 2u + s->now_ms / 130u) > 100) kso_px(c, x, y - 1, true);
    }

    /* Dithered slanted light rays from above the surface. */
    for (int k = 0; k < 4; k++) {
        int bx = 6 + k * 15 + kso_sin32(s->now_ms / 500u + (uint32_t)k * 8u) * 4 / 127;
        for (int t = 0; t <= 20; t += 2) {
            kso_px(c, bx + t * 8 / 20, t + 2, true);
        }
    }

    /* Fish crossing underwater; a fresh keypress lunges it at the surface. */
    uint32_t t = s->now_ms % OC_FISH_MS;
    int fx = -14 + (int)(t * 82u / OC_FISH_MS);
    uint32_t dt = s->now_ms - s->last_press_ms;
    int fy = 58 + kso_sin32(s->now_ms / 280u) * 10 / 127;
    if (dt < OC_BITE_MS) fy -= (int)((OC_BITE_MS - dt) * 22u / OC_BITE_MS);
    oc_fish(c, fx, fy);

    /* Splash droplets and surface ripples while the bite is fresh. */
    if (dt < OC_BITE_MS) {
        int r = (int)(dt / 150u);
        if (r > 6) r = 6;
        int sx = fx + 6;
        kso_hline(c, sx - r, 24, 2 * r + 1, true);
        if (r >= 3) kso_hline(c, sx - r + 2, 25, 2 * r - 3, true);
        for (int i = 0; i < 6; i++) {
            int d = 4 + (int)(dt / 120u) + (i & 1);
            int dx = kso_sin32((uint32_t)i * 11u + dt / 40u) * d / 127;
            kso_px(c, sx + dx, 23 - d, true);
            kso_px(c, sx - dx, 23 - d + 1, true);
        }
    }

    /* Rising bubbles. */
    for (int i = 0; i < 7; i++) {
        uint32_t h = oc_hash((uint32_t)i * 3u + 5u);
        uint32_t period = 2400u + (h & 3u) * 500u;
        uint32_t age = (s->now_ms + h * 41u) % period;
        int y = 104 - (int)(age * 76u / period);
        int x = 8 + (int)(h % 48u) + kso_sin32(s->now_ms / 200u + (uint32_t)i * 5u) * 3 / 127;
        kso_fill_circle(c, x, y, 1, true);
    }

    /* Swaying seaweed along the bottom. */
    for (int w = 0; w < 2; w++) {
        int wx = 50 + w * 10;
        for (int y = 100; y <= 118; y++) {
            int x = wx + kso_sin32((uint32_t)y / 3u + s->now_ms / 300u + (uint32_t)w * 9u) * 2 / 127;
            kso_px(c, x, y, true);
        }
    }
}

static void oc_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t depth = (s->now_ms / 350u) % 45u;

    /* Depth meter gauge with a moving marker line. */
    kso_draw_text(c, 2, 16, "DEPTH", true);
    oc_draw_u32(c, 2, 26, depth);
    kso_draw_text(c, 2, 36, "M", true);
    kso_rect(c, 2, 48, 10, 70, true);
    int h = (int)(depth * 66u / 45u);
    if (h > 0) kso_fill_rect(c, 4, 116 - h, 6, h, true);
    kso_hline(c, 0, 116 - h, 14, true);

    /* Prismarine-style beam shimmering down to the depth marker. */
    int bot = 48 + h;
    kso_vline(c, 40, 2, bot - 2, true);
    kso_vline(c, 47, 2, bot - 2, true);
    uint32_t seed = s->now_ms / 80u;
    for (int i = 0; i < 16; i++) {
        uint32_t hs = oc_hash(seed * 17u + (uint32_t)i);
        int span = bot - 2;
        if (span < 4) span = 4;
        int yy = 3 + (int)((hs >> 8) % (uint32_t)span);
        int xx = 41 + (int)(hs & 5u);
        if (((hs >> 5) & 3u) != 0u) kso_px(c, xx, yy, true);
    }

    kso_draw_text(c, 30, 122, "OCEAN", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) oc_render_left(c, s);
    else oc_render_right(c, s);
}
