// Animation: always
/*
 * PoC 943 — "Ghast Wail"
 *
 * Left: a blocky ghast bobs in a nether sky, its mouth opens in a slow wail
 *       cycle with dangling swaying tentacles and a spawn sparkle at full
 *       wail; sparse ash motes drift past.
 * Right: the fired tear arcs across the panel with a trail, lands on the
 *        netherrack floor and pops into a small dashed blast; denser ash
 *        drifts here too.
 *
 * Motion: the ghast dips for one frame just before firing (anticipation);
 *        the tear flies a half-sine arc (rises then falls); the blast ring
 *        expands ease-out and its six rays reveal staggered one per frame,
 *        each growing ease-out on its own clock; the spawn spark falls
 *        ease-in like gravity. The spawn spark and the blast ring dissolve
 *        through the 4x4 Bayer matrix (kmo_dither_px / kmo_fade_out_level)
 *        instead of a hard cut / binary dash pattern.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define GH_WAIL 3600u
#define GH_SHOT 4200u
#define GH_FIRE 1200u
#define GH_FLY_MS 1200u
#define GH_BLAST_MS 700u

static uint32_t gh_hash(uint32_t i) {
    return (i * 2246822519u + 7u) >> 24;
}

/* Mouth opening 0..8 following a slow sine wail cycle. */
static int gh_mouth_open(uint32_t now) {
    uint32_t w = now % GH_WAIL;
    return (kso_sin32(w * 32u / GH_WAIL) + 127) * 8 / 254;
}

static void gh_render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t sc = now % GH_SHOT;
    int bob = kso_sin32(now / 700u) * 4 / 127;
    /* anticipation: one-frame dip in the 100 ms before the tear fires */
    if (sc >= GH_FIRE - 100u && sc < GH_FIRE) bob += 2;
    int cy = 44 + bob;
    int open = gh_mouth_open(now);

    /* nether sky specks */
    for (uint32_t i = 0; i < 8u; i++) {
        int x = (int)(gh_hash(i * 5u + 1u) & 63u);
        int y = 4 + (int)(gh_hash(i * 5u + 2u) % 30u);
        kso_px(c, x, y, true);
    }

    /* body with the face carved dark */
    kso_fill_round_rect(c, 14, cy, 36, 26, 6, true);
    kso_fill_rect(c, 22, cy + 8, 5, 4, false);
    kso_fill_rect(c, 37, cy + 8, 5, 4, false);
    kso_fill_rect(c, 28, cy + 16, 8, open, false);
    if (open >= 7) {
        kso_fill_rect(c, 29, cy + 23, 6, 2, false);
    }

    /* dangling swaying tentacles */
    int bot = cy + 26;
    for (int i = 0; i < 5; i++) {
        int x = 18 + i * 7;
        int sway = kso_sin32(now / 300u + (uint32_t)i * 7u) * 3 / 127;
        int len = 8 + (i & 1) * 4;
        kso_vline(c, x + sway, bot, len, true);
    }

    /* spawn sparkle at full wail, where the tear leaves the mouth;
       the spark dissolves through the Bayer matrix as it falls */
    if (sc >= GH_FIRE && sc < GH_FIRE + 300u) {
        uint32_t h = gh_hash(sc / 60u);
        int sx = 32 + (int)(h % 9u) - 4;
        /* ease-in fall: the spark accelerates downward like gravity */
        int sy = cy + 26 + kmo_ease_in(sc - GH_FIRE, 300u) * 14 / 1000;
        int lvl = kmo_fade_out_level(sc - GH_FIRE, 300u);
        kmo_dither_px(c, sx, sy, lvl);
        kmo_dither_px(c, sx + 1, sy, lvl);
    }

    /* sparse drifting ash */
    for (int i = 0; i < 14; i++) {
        uint32_t h = gh_hash((uint32_t)i * 13u + 4u);
        int x = (int)(h & 63u) + kso_sin32(now / 500u + (uint32_t)i) * 3 / 127;
        int y = (int)((now / 46u + (h >> 6) * 37u) % 128u);
        kso_px(c, x, y, true);
    }
}

static void gh_render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    uint32_t sc = now % GH_SHOT;

    /* netherrack floor with block tops */
    kso_hline(c, 0, 118, 64, true);
    for (int x = 3; x < 60; x += 12) {
        kso_rect(c, x, 108, 9, 10, true);
    }

    if (sc >= GH_FIRE && sc < GH_FIRE + GH_FLY_MS) {
        /* tear arcing across the panel with a trail */
        uint32_t t = sc - GH_FIRE;
        int tx = 10 + (int)(t * 44u / GH_FLY_MS);
        /* half-sine arc: rises then falls back to the blast height */
        int ty = 44 - kso_sin32(t * 16u / GH_FLY_MS) * 14 / 127;
        for (int k = 1; k <= 3; k++) {
            int bx = tx - k * 5;
            if (bx >= 0) kso_px(c, bx, ty + k, true);
        }
        kso_fill_circle(c, tx, ty, 2, true);
        kso_px(c, tx, ty - 3, true);
    } else if (sc >= GH_FIRE + GH_FLY_MS && sc < GH_FIRE + GH_FLY_MS + GH_BLAST_MS) {
        /* small dashed blast where the tear lands */
        uint32_t u = sc - GH_FIRE - GH_FLY_MS;
        int lx = 54;
        int ly = 44;
        /* ease-out: the shockwave ring decelerates as it expands;
           density fades through the Bayer matrix over the tail (was a
           binary dash pattern) */
        int r = kmo_ease_out(u, GH_BLAST_MS) * 23 / 1000;
        if (r > 18) r = 18;
        int lvl = u > 400u ? kmo_fade_out_level(u - 400u, GH_BLAST_MS - 400u) : 16;
        for (int a = 0; a < 16; a++) {
            int px = lx + kso_sin32((uint32_t)a * 2u) * r / 127;
            int py = ly + kso_sin32((uint32_t)a * 2u + 8u) * r / 127;
            kmo_dither_px(c, px, py, lvl);
        }
        /* stagger: one ray per frame, each growing ease-out on its own clock */
        for (int i = 0; i < 6; i++) {
            uint32_t d = (uint32_t)i * 100u;
            if (u < d) continue;
            int len = kmo_ease_out(u - d, GH_BLAST_MS) * 8 / 1000;
            if (len > 7) len = 7;
            uint32_t h = gh_hash((uint32_t)i * 7u + 9u);
            kso_line(c, lx, ly, lx + kso_sin32(h & 31u) * len / 127,
                     ly + kso_sin32((h & 31u) + 8u) * len / 127, true);
        }
    }

    /* denser drifting ash */
    for (int i = 0; i < 26; i++) {
        uint32_t h = gh_hash((uint32_t)i * 17u + 8u);
        int x = (int)(h & 63u) + kso_sin32(now / 430u + (uint32_t)i * 3u) * 3 / 127;
        int y = (int)((now / 38u + (h >> 6) * 41u) % 128u);
        kso_px(c, x, y, true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) gh_render_left(c, s);
    else gh_render_right(c, s);
}
