// Animation: balanced
/*
 * PoC 963 — "Ocean Depths".
 *
 * Left: a bobbing surface wave with dithered light rays, a blocky fish
 *       crossing among rising bubbles; a fresh keypress makes it lunge
 *       for a bite and splash at the surface.
 * Right: a depth meter cycling with time plus a shimmering
 *        prismarine-style light beam reaching down to the depth marker.
 *
 * Motion pass: the fish crosses ease-in-out; a keypress bite gets a
 *       100 ms anticipation dip, an eased lunge and a gravity fall-back,
 *       with the splash retimed to the impact (eased ripple, arcing
 *       droplets). Bubbles rise ease-out and each depth step eases
 *       within its 350 ms slot. The light rays, splash, bubbles and beam
 *       shimmer fade through the 4x4 Bayer matrix (kmo_dither_px /
 *       kmo_fade_*_level) instead of hard on/off patterns.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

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

    /* Slanted light rays from above the surface, shimmering by Bayer
       density (was a fixed dotted pattern). */
    for (int k = 0; k < 4; k++) {
        int bx = 6 + k * 15 + kso_sin32(s->now_ms / 500u + (uint32_t)k * 8u) * 4 / 127;
        uint32_t tw = (s->now_ms / 100u + (uint32_t)k * 8u) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        if (lvl < 4) lvl = 4; /* keep rays faintly visible */
        for (int t = 0; t <= 20; t += 2) {
            kmo_dither_px(c, bx + t * 8 / 20, t + 2, lvl);
        }
    }

    /* Fish crossing underwater; a fresh keypress lunges it at the surface. */
    uint32_t t = s->now_ms % OC_FISH_MS;
    /* Ease-in-out crossing: accelerates mid-screen, glides off the edge. */
    int fx = -14 + kmo_ease_in_out_long(t, OC_FISH_MS) * 82 / 1000;
    uint32_t dt = s->now_ms - s->last_press_ms;
    int fy = 58 + kso_sin32(s->now_ms / 280u) * 10 / 127;
    if (dt < OC_BITE_MS) {
        /* Anticipation dip, eased lunge up, gravity follow-through down. */
        if (dt < 100u) {
            fy += (int)((100u - dt) * 2u / 100u);
        } else if (dt < 400u) {
            fy -= kmo_ease_out(dt - 100u, 300u) * 22 / 1000;
        } else {
            fy -= (1000 - kmo_ease_in(dt - 400u, OC_BITE_MS - 400u)) * 22 / 1000;
        }
    }
    oc_fish(c, fx, fy);

    /* Splash follows the impact (the fish reaches the surface at dt=400):
     * ripple expands ease-out, droplets arc up and fall back; both fade
     * through the Bayer matrix over the final 200 ms. */
    if (dt >= 400u && dt < OC_BITE_MS + 200u) {
        uint32_t sdt = dt - 400u;
        int r = kmo_ease_out(sdt, 700u) * 6 / 1000;
        int sx = fx + 6;
        int lvl = sdt > 500u ? kmo_fade_out_level(sdt - 500u, 200u) : 16;
        kmo_dither_hline(c, sx - r, 24, 2 * r + 1, lvl);
        if (r >= 3) kmo_dither_hline(c, sx - r + 2, 25, 2 * r - 3, lvl);
        for (int i = 0; i < 6; i++) {
            int d = 3 + kso_sin32(sdt * 16u / 700u) * 5 / 127 + (i & 1);
            int dx = kso_sin32((uint32_t)i * 11u + sdt / 40u) * d / 127;
            kmo_dither_px(c, sx + dx, 23 - d, lvl);
            kmo_dither_px(c, sx - dx, 23 - d + 1, lvl);
        }
    }

    /* Rising bubbles; each fades in at the depth and dissolves through the
       Bayer matrix as it reaches the surface. */
    for (int i = 0; i < 7; i++) {
        uint32_t h = oc_hash((uint32_t)i * 3u + 5u);
        uint32_t period = 2400u + (h & 3u) * 500u;
        uint32_t age = (s->now_ms + h * 41u) % period;
        /* Ease-out rise: bubbles slow as they near the surface. */
        int y = 104 - kmo_ease_out_long(age, period) * 76 / 1000;
        int x = 8 + (int)(h % 48u) + kso_sin32(s->now_ms / 200u + (uint32_t)i * 5u) * 3 / 127;
        int lvl = age < 100u ? kmo_fade_in_level(age, 100u)
                : age > period - 150u ? kmo_fade_out_level(age - (period - 150u), 150u)
                : 16;
        kmo_dither_px(c, x, y, lvl);
        kmo_dither_px(c, x + 1, y, lvl);
        kmo_dither_px(c, x - 1, y, lvl);
        kmo_dither_px(c, x, y + 1, lvl);
        kmo_dither_px(c, x, y - 1, lvl);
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
    uint32_t frac = s->now_ms % 350u;

    /* Depth meter gauge with a moving marker line. */
    kso_draw_text(c, 2, 16, "DEPTH", true);
    oc_draw_u32(c, 2, 26, depth);
    kso_draw_text(c, 2, 36, "M", true);
    kso_rect(c, 2, 48, 10, 70, true);
    /* Each depth step eases out within its 350 ms slot instead of snapping. */
    int h = (int)((depth * 1000u + (uint32_t)kmo_ease_out(frac, 350u)) * 66u / 45000u);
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
        /* shimmer twinkles by Bayer density (was a binary hash gate) */
        uint32_t tw = (s->now_ms / 100u + (uint32_t)i * 5u + (hs & 7u)) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, xx, yy, lvl);
    }

    kso_draw_text(c, 30, 122, "OCEAN", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) oc_render_left(c, s);
    else oc_render_right(c, s);
}
