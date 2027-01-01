// Animation: always
/*
 * PoC 54 - "Shield Ricochet" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. An original geometric star disc follows
 * a fixed 6400 ms boomerang cycle, with every pixel derived from the state
 * snapshot. No copied character sprite, logo, or insignia is used.
 *
 * Left:  full-screen ricochet arena with three wall-hit spark bursts, a
 *        dotted afterimage trail, and two bullseyes that flash on pass-through.
 * Right: target close-up with an orbiting disc, accumulating rim hit pips,
 *        and a throw counter. WPM sets trail length; a recent press adds a
 *        press-seeded spark burst on the corresponding half.
 *
 * Motion: decelerate (ease-out) family on every throw leg and the spark
 *         bursts; each straight leg bows on a sine arc (perpendicular offset).
 *         Hero = the disc's ricochet path; support = wall sparks, target
 *         flashes, afterimage trail; texture = orbit rings and rim pips.
 *         Anticipation: the final 100 ms of the cycle winds the disc up
 *         against the launch direction. Follow-through: wall sparks Bayer-fade
 *         over 600 ms after each impact while the trail settles behind the
 *         disc. Stagger: trail afterimages sample every 100 ms and rim pips
 *         advance one per 400 ms. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define MV_CYCLE_MS 6400u
#define MV_SPARK_MS 600u
#define MV_TARGET_FLASH_MS 400u
#define MV_ORBIT_CX 32
#define MV_ORBIT_CY 54
#define MV_ORBIT_R 23
#define MV_PIP_R 29

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Ease-out on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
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

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

typedef struct {
    int x;
    int y;
} mv_point_t;

/* Original 7x7 four-point star, row-major and MSB-first. */
static const uint8_t MV_STAR[7] = {
    0x10, 0x10, 0x38, 0xFE, 0x38, 0x10, 0x10
};

static uint32_t mv_hash(uint32_t i, uint32_t seed) {
    return ((i + 1u) * 2654435761u + seed * 97u + 97u) >> 24;
}

/* Launch, two side-wall ricochets, then a descending 1.25-turn spiral.
 * Every leg eases out (fast throw, decelerating into the wall) and bows on
 * a sine arc; the cycle ends with a 100 ms wind-up counter-move. */
static void mv_path_pos(uint32_t phase, mv_point_t *p) {
    phase %= MV_CYCLE_MS;
    if (phase < 1000u) {
        int t = ease_out((int)(phase * 256u / 1000u));
        int arc = kso_sin32(phase * 16u / 1000u) * 4 / 127;
        p->x = 32 + (7 - 32) * t / 256;
        p->y = 110 + (92 - 110) * t / 256 + arc;
        /* Anticipation: the launch starts from the wound-up counter-pose. */
        if (phase < 100u) {
            int wind = 256 - ease_out((int)(phase * 256u / 100u));
            p->x += wind * 3 / 256;
            p->y += wind * 2 / 256;
        }
    } else if (phase < 2000u) {
        uint32_t t = phase - 1000u;
        int e = ease_out((int)(t * 256u / 1000u));
        int arc = kso_sin32(t * 16u / 1000u) * 4 / 127;
        p->x = 7 + (56 - 7) * e / 256;
        p->y = 92 + (60 - 92) * e / 256 - arc;
    } else if (phase < 3000u) {
        uint32_t t = phase - 2000u;
        int e = ease_out((int)(t * 256u / 1000u));
        int arc = kso_sin32(t * 16u / 1000u) * 4 / 127;
        p->x = 56 + (7 - 56) * e / 256;
        p->y = 60 + (24 - 60) * e / 256 + arc;
    } else {
        uint32_t t = phase - 3000u;
        uint32_t span = MV_CYCLE_MS - 3000u;
        uint32_t angle = 24u + t * 40u / span;
        int radius = 25 - (int)(t * 15u / span);
        p->x = 32 + kso_sin32(angle) * radius / 127;
        p->y = 24 + (int)(t * 86u / span);
        /* Anticipation: the final 100 ms winds up against the launch
         * direction, meeting the counter-pose the launch starts from. */
        if (phase >= MV_CYCLE_MS - 100u) {
            int wind = ease_out((int)((phase - (MV_CYCLE_MS - 100u)) *
                                      256u / 100u));
            p->x += (35 - p->x) * wind / 256;
            p->y += (112 - p->y) * wind / 256;
        }
    }
}

static void mv_orbit_pos(uint32_t angle, int radius, mv_point_t *p) {
    p->x = MV_ORBIT_CX + kso_sin32(angle) * radius / 127;
    p->y = MV_ORBIT_CY + kso_sin32(angle + 8u) * radius / 127;
}

/* Midpoint circle outline, optionally leaving a dotted afterimage-style ring. */
static void mv_ring(kso_canvas_t *c, int cx, int cy, int r, bool dotted) {
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        if (!dotted || ((x + y) & 1) == 0) {
            kso_px(c, cx + x, cy + y, true);
            kso_px(c, cx + y, cy + x, true);
            kso_px(c, cx - y, cy + x, true);
            kso_px(c, cx - x, cy + y, true);
            kso_px(c, cx - x, cy - y, true);
            kso_px(c, cx - y, cy - x, true);
            kso_px(c, cx + y, cy - x, true);
            kso_px(c, cx + x, cy - y, true);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* A bold open disc with an original star cut-in and two rim notches. */
static void mv_disc(kso_canvas_t *c, int cx, int cy) {
    kso_fill_circle(c, cx, cy, 5, true);
    kso_fill_circle(c, cx, cy, 3, false);
    kso_blit_mask(c, cx - 3, cy - 3, 7, 7, MV_STAR, true);
    kso_px(c, cx - 4, cy - 3, false);
    kso_px(c, cx + 4, cy + 3, false);
}

static void mv_sparks(kso_canvas_t *c, int cx, int cy, uint32_t age,
                      uint32_t seed, int count) {
    if (age >= MV_SPARK_MS) return;
    /* Ease-out burst with a Bayer fade and a gravity droop (follow-through
     * after each wall impact). */
    int level = 16 - (int)(age * 16u / MV_SPARK_MS);
    int grow = ease_out((int)(age * 256u / MV_SPARK_MS));
    for (int i = 0; i < count; i++) {
        uint32_t h = mv_hash((uint32_t)i, seed);
        uint32_t dir = (h + (uint32_t)i * 5u) & 31u;
        uint32_t speed = 5u + (h >> 5) % 5u;
        int dist = 1 + grow * (int)speed / 256;
        int x = cx + kso_sin32(dir) * dist / 127;
        int y = cy + kso_sin32(dir + 8u) * dist / 127
                + (int)(age * age / 30000u);
        dither_px(c, x, y, level);
        if (age < 200u && (i & 1) == 0) dither_px(c, x + 1, y, level);
    }
    if (age < 100u) kso_fill_circle(c, cx, cy, 2, true);
}

static uint32_t mv_cycle_age(uint32_t phase, uint32_t event_phase) {
    return (phase + MV_CYCLE_MS - event_phase) % MV_CYCLE_MS;
}

static void mv_target(kso_canvas_t *c, int cx, int cy, int r,
                      uint32_t phase, uint32_t hit_phase) {
    mv_ring(c, cx, cy, r, true);
    mv_ring(c, cx, cy, r - 3, true);
    kso_px(c, cx, cy, true);
    if (mv_cycle_age(phase, hit_phase) < MV_TARGET_FLASH_MS) {
        mv_ring(c, cx, cy, r, false);
        mv_ring(c, cx, cy, r - 3, false);
        kso_line(c, cx - 2, cy, cx + 2, cy, true);
        kso_line(c, cx, cy - 2, cx, cy + 2, true);
        kso_px(c, cx - r - 2, cy, true);
        kso_px(c, cx + r + 2, cy, true);
        kso_px(c, cx, cy - r - 2, true);
        kso_px(c, cx, cy + r + 2, true);
    }
}

static int mv_trail_len(uint8_t wpm) {
    int n = 4 + (int)(wpm / 8u);
    if (n > 20) n = 20;
    return n;
}

static void mv_left_trail(kso_canvas_t *c, uint32_t phase, uint8_t wpm) {
    int n = mv_trail_len(wpm);
    if (n > 10) n = 10;
    for (int i = n; i >= 1; i--) {
        /* Stagger: afterimages sample the path every 100 ms back. */
        uint32_t back = (uint32_t)i * 100u;
        uint32_t sample = (phase + MV_CYCLE_MS - back % MV_CYCLE_MS) % MV_CYCLE_MS;
        mv_point_t p;
        mv_path_pos(sample, &p);
        if (i <= 3) {
            kso_fill_circle(c, p.x, p.y, 1, true);
        } else if (i <= 6 || (i & 1) == 0) {
            kso_px(c, p.x, p.y, true);
        }
    }
}

static void mv_right_trail(kso_canvas_t *c, uint32_t angle, uint8_t wpm) {
    int n = mv_trail_len(wpm);
    if (n > 12) n = 12;
    for (int i = n; i >= 1; i--) {
        mv_point_t p;
        uint32_t sample = (angle + 32u - (uint32_t)i) & 31u;
        mv_orbit_pos(sample, MV_ORBIT_R, &p);
        if (i <= 2) {
            kso_fill_circle(c, p.x, p.y, 1, true);
        } else if ((i & 1) == 0) {
            kso_px(c, p.x, p.y, true);
        }
    }
}

static void mv_draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    } while (v > 0u);
    int width = (10 - i) * 6 - 1;
    kso_draw_text(c, cx - width / 2, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % MV_CYCLE_MS;
    mv_point_t disc;
    mv_path_pos(phase, &disc);

    kso_draw_text_centered(c, 32, 2, "RICOCHET", true);
    kso_rect(c, 2, 12, 60, 106, true);
    mv_target(c, 20, 101, 7, phase, 500u);
    mv_target(c, 31, 76, 8, phase, 1500u);
    mv_left_trail(c, phase, s->wpm);

    mv_sparks(c, 7, 92, mv_cycle_age(phase, 1000u), 11u, 8);
    mv_sparks(c, 56, 60, mv_cycle_age(phase, 2000u), 23u, 8);
    mv_sparks(c, 7, 24, mv_cycle_age(phase, 3000u), 37u, 8);
    mv_sparks(c, disc.x, disc.y, s->now_ms - s->last_press_ms,
              s->left_presses, 6 + (int)(s->left_presses & 3u));
    mv_disc(c, disc.x, disc.y);

    kso_draw_text(c, 3, 120, "WPM", true);
    mv_draw_u32_centered(c, 45, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t phase = s->now_ms % MV_CYCLE_MS;
    uint32_t angle = phase * 32u / MV_CYCLE_MS;
    uint32_t hits = phase * 16u / MV_CYCLE_MS;
    mv_point_t disc;
    mv_orbit_pos(angle, MV_ORBIT_R, &disc);

    kso_draw_text_centered(c, 32, 2, "TARGET", true);
    kso_draw_text_centered(c, 32, 12, "STAR DISC", true);
    mv_ring(c, MV_ORBIT_CX, MV_ORBIT_CY, 17, false);
    mv_ring(c, MV_ORBIT_CX, MV_ORBIT_CY, 10, true);
    mv_ring(c, MV_ORBIT_CX, MV_ORBIT_CY, 4, false);
    kso_fill_circle(c, MV_ORBIT_CX, MV_ORBIT_CY, 2, true);
    mv_right_trail(c, angle, s->wpm);

    for (int i = 0; i < 16; i++) {
        mv_point_t pip;
        mv_orbit_pos((uint32_t)i * 2u, MV_PIP_R, &pip);
        if ((uint32_t)i < hits) {
            kso_fill_circle(c, pip.x, pip.y, 1, true);
        } else if ((uint32_t)i == hits) {
            kso_fill_circle(c, pip.x, pip.y, 2, true);
        } else {
            kso_px(c, pip.x, pip.y, true);
        }
    }

    mv_sparks(c, disc.x, disc.y, s->now_ms - s->last_press_ms,
              s->right_presses, 6 + (int)(s->right_presses & 3u));
    mv_disc(c, disc.x, disc.y);

    bool pressed = s->now_ms - s->last_press_ms < MV_SPARK_MS;
    kso_draw_text_centered(c, 32, 92, pressed ? "HIT" : "ORBIT", true);
    kso_draw_text_centered(c, 32, 103, "THROW", true);
    mv_draw_u32_centered(c, 32, 113, s->now_ms / MV_CYCLE_MS + 1u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
