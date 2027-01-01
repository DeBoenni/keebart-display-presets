// Animation: always
/*
 * PoC 929 — "Mystic Portal" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. Every frame is derived from now_ms and
 * the state snapshot; there is no persistent mutable state. Typing widens
 * the gate by a few pixels, with a short press-afterglow that decays.
 * The artwork is an original geometric rune gate, not a franchise sprite.
 *
 * Left:  a circular portal with a counter-rotating rune ring, dashed spiral
 *        arcs, and a mirrored mini-starfield visible through the opening.
 * Right: the same gate edge-on as a thin ellipse, with deterministic
 *        particles streaming through it and a WPM readout.
 *
 * Motion: decelerate (ease-out) family on the gate opening; ease-in decay on
 *         the press afterglow. Hero = the gate opening on a press (100 ms
 *         anticipation dip, then a 200 ms ease-out expansion); support =
 *         counter-rotating rune ring and particle streams; texture =
 *         starfield twinkle and edge stars. Follow-through: interior stars
 *         Bayer-fade in staggered 100 ms apart (cap 500 ms) after the gate
 *         opens, and particle trails thin out via Bayer density. All
 *         durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define PORTAL_CX          32
#define PORTAL_CY          60
#define PORTAL_EDGE_CY     56
#define PORTAL_BASE_R      20
#define PORTAL_MAX_BOOST   5
#define PORTAL_PRESS_MS    1200u
#define PORTAL_STAR_COUNT  10u
#define PORTAL_PARTICLES   14u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Easing on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
 * ordered dither simulates opacity on the 1-bit panel.
 * ------------------------------------------------------------------------ */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Original tiny geometric marks, row-major MSB-first 1bpp. */
static const uint8_t PORTAL_RUNES[4][5] = {
    {0x40u, 0xA0u, 0x40u, 0xA0u, 0x40u},
    {0x80u, 0x40u, 0x20u, 0x40u, 0x80u},
    {0xA0u, 0x40u, 0xE0u, 0x40u, 0xA0u},
    {0x20u, 0x60u, 0x40u, 0x60u, 0x20u}
};

/* An original five-pixel spark for star and particle highlights. */
static const uint8_t PORTAL_SPARK[5] = {
    0x20u, 0x20u, 0xF8u, 0x20u, 0x20u
};

/* Deterministic pseudo-random placement; unsigned overflow is intentional. */
static uint32_t portal_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

/* Unsigned subtraction keeps the press age valid across the ms wrap. */
static uint32_t portal_press_age(const kso_state_t *s) {
    if (s->last_press_ms == 0u && s->left_presses == 0u &&
        s->right_presses == 0u) {
        return UINT32_MAX;
    }
    return s->now_ms - s->last_press_ms;
}

/* WPM gives a steady opening; a recent press adds an afterglow that decays
 * on an ease-in curve (fast drop, gentle tail). */
static int portal_boost(const kso_state_t *s) {
    int boost = (int)(s->wpm / 32u);
    uint32_t age = portal_press_age(s);
    if (boost > 3) boost = 3;
    if (age < PORTAL_PRESS_MS) {
        int remaining = (int)((PORTAL_PRESS_MS - age) * 256u / PORTAL_PRESS_MS);
        boost += ease_in(remaining) * PORTAL_MAX_BOOST / 256;
    }
    if (boost > PORTAL_MAX_BOOST) boost = PORTAL_MAX_BOOST;
    return boost;
}

/* Gate radius on an eased press timeline: a 100 ms anticipation dip, then a
 * 200 ms ease-out opening toward the WPM/afterglow target radius. */
static int portal_radius(const kso_state_t *s) {
    uint32_t age = portal_press_age(s);
    int target = PORTAL_BASE_R + portal_boost(s);
    if (age < 100u) return PORTAL_BASE_R - 1;
    if (age < 300u) {
        int t = ease_out((int)((age - 100u) * 256u / 200u));
        int from = PORTAL_BASE_R - 1;
        return from + (target - from) * t / 256;
    }
    return target;
}

/* One integer parametric point; phase + 8 is cosine on the 32-step table. */
static void portal_point(int cx, int cy, int rx, int ry, uint32_t phase,
                         int *x, int *y) {
    *x = cx + (kso_sin32(phase) * rx) / 127;
    *y = cy + (kso_sin32(phase + 8u) * ry) / 127;
}

/* Connected 32-segment ellipse, optionally broken into rotating dashes. */
static void portal_ring(kso_canvas_t *c, int cx, int cy, int rx, int ry,
                        uint32_t phase, bool dashed) {
    int x0, y0, x1, y1;
    portal_point(cx, cy, rx, ry, phase, &x0, &y0);
    for (uint32_t i = 1u; i <= 32u; i++) {
        portal_point(cx, cy, rx, ry, phase + i, &x1, &y1);
        if (!dashed || (i & 1u) == 0u) {
            kso_line(c, x0, y0, x1, y1, true);
        }
        x0 = x1;
        y0 = y1;
    }
}

/* Outer circle, dashed inner rim, and sixteen radial rune ticks. */
static void portal_rune_ring(kso_canvas_t *c, int cx, int cy, int r,
                             uint32_t phase) {
    portal_ring(c, cx, cy, r, r, phase, false);
    portal_ring(c, cx, cy, r - 3, r - 3, phase, true);
    for (int i = 0; i < 16; i++) {
        uint32_t a = phase + (uint32_t)i * 2u;
        int x0, y0, x1, y1;
        portal_point(cx, cy, r - 2, r - 2, a, &x0, &y0);
        portal_point(cx, cy, r + 2, r + 2, a, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        if ((i & 3) == 0) {
            int x, y;
            portal_point(cx, cy, r, r, a, &x, &y);
            kso_blit_mask(c, x - 1, y - 2, 3, 5, PORTAL_RUNES[i / 4], true);
        }
    }
}

/* Three dashed spiral arms; reverse phase makes them oppose the rune ring. */
static void portal_swirl(kso_canvas_t *c, int cx, int cy, int r,
                         uint32_t phase) {
    uint32_t reverse = 0u - phase;
    for (int arm = 0; arm < 3; arm++) {
        int px = 0;
        int py = 0;
        for (int step = 0; step < 8; step++) {
            int rr = 4 + step * (r - 8) / 7;
            uint32_t a = reverse + (uint32_t)arm * 10u +
                         (uint32_t)step * 2u;
            int x, y;
            portal_point(cx, cy, rr, rr, a, &x, &y);
            if (step > 0 && (step & 1) == 1) {
                kso_line(c, px, py, x, y, true);
            }
            px = x;
            py = y;
        }
    }
}

/* Hash-placed stars in mirrored pairs, clipped to the dark inner opening.
 * After a press they Bayer-fade in staggered 100 ms apart (cap 500 ms) —
 * follow-through one beat behind the gate opening. */
static void portal_starfield(kso_canvas_t *c, int cx, int cy, int r,
                             uint32_t now_ms, uint32_t open_age) {
    int span = r - 6;
    int limit = span * span;
    for (uint32_t i = 0; i < PORTAL_STAR_COUNT; i++) {
        uint32_t hx = portal_hash(i * 2u + 3u);
        uint32_t hy = portal_hash(i * 2u + 29u);
        int dx = (int)(hx % (uint32_t)(span * 2 + 1)) - span;
        int dy = (int)(hy % (uint32_t)(span * 2 + 1)) - span;
        int x, y;
        int level = 16;
        if (dx * dx + dy * dy > limit) continue;
        if (((now_ms / 200u + i) & 3u) == 0u) continue;
        if (open_age != UINT32_MAX) {
            uint32_t start = 100u + (i % 5u) * 100u;
            if (open_age < start) continue;
            if (open_age < start + 200u) {
                level = (int)((open_age - start) * 16u / 200u) + 1;
            }
        }
        x = cx + dx;
        y = cy + dy;
        dither_px(c, x, y, level);
        dither_px(c, cx - dx, y, level);
        if ((i & 1u) == 0u) {
            dither_px(c, x, cy - dy, level);
            dither_px(c, cx - dx, cy - dy, level);
        }
        if ((i % 5u) == 0u) {
            dither_px(c, x - 1, y, level);
            dither_px(c, x + 1, y, level);
            dither_px(c, x, y - 1, level);
            dither_px(c, x, y + 1, level);
        }
    }
}

/* A thin vertical ellipse with a counter-rotating dashed inner edge. */
static void portal_edge_ring(kso_canvas_t *c, int cx, int cy, int rx, int ry,
                             uint32_t phase) {
    portal_ring(c, cx, cy, rx, ry, phase, false);
    portal_ring(c, cx, cy, rx - 2, ry - 4, 0u - phase, true);
    for (int i = 0; i < 12; i++) {
        uint32_t a = phase + (uint32_t)i * 32u / 12u;
        int x0, y0, x1, y1;
        portal_point(cx, cy, rx - 1, ry - 2, a, &x0, &y0);
        portal_point(cx, cy, rx + 1, ry + 2, a, &x1, &y1);
        if ((i & 1) == 0) kso_line(c, x0, y0, x1, y1, true);
        else kso_px(c, x1, y1, true);
    }
}

/* Sparse background stars keep the edge-on half alive between particles. */
static void portal_edge_stars(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 18u; i++) {
        int x = (int)(portal_hash(i * 3u + 1u) % 64u);
        int y = 24 + (int)(portal_hash(i * 3u + 2u) % 68u);
        if (((now_ms / 200u + i) & 3u) == 0u) continue;
        kso_px(c, x, y, true);
        if ((portal_hash(i + 71u) & 4u) != 0u) kso_px(c, x + 1, y, true);
    }
}

/* Two opposite streams, with short deterministic trails and bright heads. */
static void portal_particles(kso_canvas_t *c, int cx, int cy, int rx,
                             uint32_t now_ms) {
    for (uint32_t i = 0; i < PORTAL_PARTICLES; i++) {
        uint32_t h = portal_hash(i * 5u + 11u);
        uint32_t travel = (now_ms / 40u + i * 13u + h) % 80u;
        int x = (int)travel - 8;
        bool forward = (i & 1u) == 0u;
        int lane = (int)(portal_hash(i * 7u + 23u) % 21u) - 10;
        int y = cy + lane + (kso_sin32(now_ms / 200u + i * 3u) * 2) / 127;
        int dir;
        if (!forward) x = 71 - x;
        dir = forward ? -1 : 1;
        for (int j = 0; j < 4; j++) {
            /* Bayer-faded trail: the tail thins out behind the bright head. */
            dither_px(c, x + dir * j, y, 16 - j * 4);
        }
        if (x >= cx - rx - 2 && x <= cx + rx + 2 && (i % 3u) == 0u) {
            kso_blit_mask(c, x - 2, y - 2, 5, 5, PORTAL_SPARK, true);
        }
    }
}

/* Three-digit-at-most WPM readout and a small horizontal meter. */
static void portal_wpm(kso_canvas_t *c, uint8_t wpm) {
    char digits[4];
    int fill = (int)((uint32_t)wpm * 56u / 255u);
    if (wpm >= 100u) {
        digits[0] = (char)('0' + wpm / 100u);
        digits[1] = (char)('0' + (wpm / 10u) % 10u);
        digits[2] = (char)('0' + wpm % 10u);
        digits[3] = '\0';
    } else if (wpm >= 10u) {
        digits[0] = (char)('0' + wpm / 10u);
        digits[1] = (char)('0' + wpm % 10u);
        digits[2] = '\0';
    } else {
        digits[0] = (char)('0' + wpm);
        digits[1] = '\0';
    }
    kso_draw_text_centered(c, 32, 99, "WPM", true);
    kso_draw_text_centered(c, 32, 110, digits, true);
    kso_rect(c, 2, 120, 60, 5, true);
    if (fill > 0) kso_fill_rect(c, 4, 122, fill, 1, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int r = portal_radius(s);
    uint32_t spin = s->now_ms / 100u;
    uint32_t swirl = s->now_ms / 100u;

    kso_draw_text_centered(c, 32, 3, "MYSTIC", true);
    kso_draw_text_centered(c, 32, 13, "PORTAL", true);
    portal_rune_ring(c, PORTAL_CX, PORTAL_CY, r + 5, spin);
    portal_swirl(c, PORTAL_CX, PORTAL_CY, r, swirl);
    portal_starfield(c, PORTAL_CX, PORTAL_CY, r, s->now_ms,
                     portal_press_age(s));
    if (((s->now_ms / 200u) & 1u) == 0u) {
        kso_blit_mask(c, PORTAL_CX - 2, PORTAL_CY - 2, 5, 5,
                      PORTAL_SPARK, true);
    }
    kso_draw_text_centered(c, 32, 112, "TYPE OPENS", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int open = portal_radius(s) - PORTAL_BASE_R;
    int rx = 5 + open / 2;
    int ry = 27 + open;
    uint32_t phase = s->now_ms / 100u;

    kso_draw_text_centered(c, 32, 3, "EDGE ON", true);
    kso_draw_text_centered(c, 32, 13, "STREAM", true);
    portal_edge_stars(c, s->now_ms);
    portal_particles(c, 32, PORTAL_EDGE_CY, rx, s->now_ms);
    portal_edge_ring(c, 32, PORTAL_EDGE_CY, rx, ry, phase);
    portal_wpm(c, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
