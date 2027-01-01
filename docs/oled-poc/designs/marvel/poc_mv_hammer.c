// Animation: events
/*
 * PoC 75 — "Hammer Strike" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: redraw on key/status changes. Each press runs an 800 ms eased
 * strike: a 200 ms ease-out wind-up (anticipation), a 200 ms ease-in drop
 * into the ground, a 100 ms impact hold, then a 400 ms Bayer-dithered effect
 * fade. Idle bob is sampled from now_ms on each redraw. All artwork is
 * original geometric pixel art and every frame is stateless/deterministic.
 *
 * Left:  a blocky rect-head war hammer swings down, strikes the ground and
 *        eases back to its hovering rest pose. A jagged bolt, expanding
 *        elliptical shock ring and branching ground cracks mark the impact.
 * Right: a geometric storm cloud bobs over a hashed city skyline. Its charge
 *        drop becomes the same bolt on the same press timeline; TOTAL HITS
 *        counts left_presses + right_presses. Drizzle uses sine motion.
 *
 * Motion: hero = the hammer drop (ease-in) and impact ring (ease-out);
 *         support = bolt, cracks, charge drop; texture = cloud bob, drizzle,
 *         skyline windows. Anticipation: 200 ms ease-out wind-up raises the
 *         hammer before the drop. Follow-through: ground cracks trail the
 *         shock ring by one 100 ms frame and the hammer recovery blends the
 *         idle bob back in. Fades use 4x4 Bayer dithering; every duration is
 *         a multiple of 100 ms.
 */
#include "oled_canvas.h"

#define STRIKE_WINDUP_MS 200u
#define STRIKE_SWING_MS  200u
#define STRIKE_HOLD_MS   100u
#define STRIKE_FADE_MS   400u
#define STRIKE_IMPACT_MS (STRIKE_WINDUP_MS + STRIKE_SWING_MS)
#define STRIKE_TOTAL_MS  (STRIKE_IMPACT_MS + STRIKE_FADE_MS)

#define HAMMER_START_TOP  (-18)
#define HAMMER_IDLE_TOP   56
#define HAMMER_IMPACT_TOP 86
#define GROUND_Y          100

#define BOLT_W 16
#define BOLT_H 28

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

static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256) + 8u) * 128) / 127;
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

/* Mask blit whose pixels thin out with a Bayer fade at level 0..16. */
static void blit_mask_dithered(kso_canvas_t *c, int x, int y, int w, int h,
                               const uint8_t *rows, int level) {
    int stride = (w + 7) / 8;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if ((rows[j * stride + (i >> 3)] & (uint8_t)(0x80u >> (i & 7))) != 0u) {
                dither_px(c, x + i, y + j, level);
            }
        }
    }
}

/* Bayer-dithered line; pixels thin out as level drops from 16 to 0. */
static void dither_line(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx;
    int ay = dy < 0 ? -dy : dy;
    int steps = ax > ay ? ax : ay;
    if (steps == 0) {
        dither_px(c, x0, y0, level);
        return;
    }
    for (int i = 0; i <= steps; i++) {
        dither_px(c, x0 + dx * i / steps, y0 + dy * i / steps, level);
    }
}

/* Eight-bit deterministic hash, used for placement and 1-bit dither fades. */
static uint32_t hash32(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* No presses yet means idle, even while both timestamps are zero. Unsigned
 * subtraction also does the right thing across the ms counter wrap. */
static uint32_t press_age(const kso_state_t *s) {
    if (s->left_presses == 0u && s->right_presses == 0u) return UINT32_MAX;
    return s->now_ms - s->last_press_ms;
}

static bool strike_effect(uint32_t age, uint32_t *effect_ms) {
    if (age < STRIKE_IMPACT_MS || age >= STRIKE_TOTAL_MS) return false;
    *effect_ms = age - STRIKE_IMPACT_MS;
    return true;
}

/* Original 16x28 jagged bolt, row-major MSB-first 1bpp. */
static const uint8_t BOLT[BOLT_H * 2] = {
    0x00, 0xC0, /* 00 ........##...... */
    0x01, 0x80, /* 01 .......##....... */
    0x01, 0x80, /* 02 .......##....... */
    0x03, 0x00, /* 03 ......##........ */
    0x03, 0x00, /* 04 ......##........ */
    0x06, 0x00, /* 05 .....##......... */
    0x06, 0x00, /* 06 .....##......... */
    0x0C, 0x00, /* 07 ....##.......... */
    0x0F, 0xFC, /* 08 ....##########.. */
    0x01, 0xFC, /* 09 .......#######.. */
    0x03, 0xC0, /* 10 ......####...... */
    0x06, 0x00, /* 11 .....##......... */
    0x0C, 0x00, /* 12 ....##.......... */
    0x18, 0x00, /* 13 ...##........... */
    0x30, 0x00, /* 14 ..##............ */
    0x3F, 0xF0, /* 15 ..##########.... */
    0x07, 0xF0, /* 16 .....#######.... */
    0x0F, 0x00, /* 17 ....####........ */
    0x18, 0x00, /* 18 ...##........... */
    0x30, 0x00, /* 19 ..##............ */
    0x30, 0x00, /* 20 ..##............ */
    0x60, 0x00, /* 21 .##............. */
    0x7F, 0x00, /* 22 .#######........ */
    0x3E, 0x00, /* 23 ..#####......... */
    0x60, 0x00, /* 24 .##............. */
    0xC0, 0x00, /* 25 ##.............. */
    0xC0, 0x00, /* 26 ##.............. */
    0x80, 0x00  /* 27 #............... */
};

/* Full flash for 100 ms, then the bolt Bayer-fades out over 300 ms. */
static void draw_bolt(kso_canvas_t *c, int x, int y, uint32_t effect_ms) {
    if (effect_ms >= STRIKE_FADE_MS) return;
    int level = effect_ms < 100u ? 16
              : 16 - (int)((effect_ms - 100u) * 16u / (STRIKE_FADE_MS - 100u));
    blit_mask_dithered(c, x, y, BOLT_W, BOLT_H, BOLT, level);
}

/* Expanding elliptical ground ring; ease-out expansion, Bayer fade-out. */
static void shock_ring(kso_canvas_t *c, int cx, int cy, uint32_t effect_ms) {
    int level = 16 - (int)(effect_ms * 16u / STRIKE_FADE_MS);
    int grow = ease_out((int)(effect_ms * 256u / STRIKE_FADE_MS));
    int rx = 4 + grow * 26 / 256;
    int ry = 1 + grow * 6 / 256;
    for (int i = 0; i < 32; i++) {
        int x = cx + kso_sin32((uint32_t)i) * rx / 127;
        int y = cy + kso_sin32((uint32_t)i + 8u) * ry / 127;
        dither_px(c, x, y, level);
        if (effect_ms < 200u) {
            dither_px(c, x + 1, y, level);
            dither_px(c, x, y + 1, level);
        }
    }
}

/* Two-segment angular cracks radiate from the hammer's impact point. */
static const int8_t CRACKS[8][6] = {
    { 0, 0, -6,  4, -17,  7 },
    { 0, 0, -4,  7, -10, 13 },
    { 0, 0, -1,  8,  -3, 15 },
    { 0, 0,  6,  3,  16,  8 },
    { 0, 0,  4,  8,   9, 14 },
    { 0, 0,  1,  9,   3, 15 },
    {-5, 0, -12, 1, -20,  2 },
    { 5, 0,  12, 2,  20,  3 }
};

static void ground_cracks(kso_canvas_t *c, uint32_t effect_ms) {
    /* Follow-through: cracks trail the shock ring by one 100 ms frame. */
    if (effect_ms < 100u) return;
    uint32_t fade_ms = effect_ms - 100u;
    int level = 16 - (int)(fade_ms * 16u / STRIKE_FADE_MS);
    for (int i = 0; i < 8; i++) {
        const int8_t *k = CRACKS[i];
        dither_line(c, 32 + k[0], GROUND_Y + k[1],
                    32 + k[2], GROUND_Y + k[3], level);
        dither_line(c, 32 + k[2], GROUND_Y + k[3],
                    32 + k[4], GROUND_Y + k[5], level);
    }
}

/* Hammer y position on an eased timeline: ease-out wind-up (anticipation),
 * ease-in drop into the ground, 100 ms impact hold, then an ease-in-out
 * recovery that blends the idle bob back in (follow-through). */
static int hammer_top(const kso_state_t *s, uint32_t age) {
    int bob = kso_sin32(s->now_ms / 400u) * 4 / 127;
    if (age >= STRIKE_TOTAL_MS) return HAMMER_IDLE_TOP + bob;
    if (age < STRIKE_WINDUP_MS) {
        int t = ease_out((int)(age * 256u / STRIKE_WINDUP_MS));
        return HAMMER_IDLE_TOP + (HAMMER_START_TOP - HAMMER_IDLE_TOP) * t / 256;
    }
    if (age < STRIKE_IMPACT_MS) {
        int t = ease_in((int)((age - STRIKE_WINDUP_MS) * 256u / STRIKE_SWING_MS));
        return HAMMER_START_TOP + (HAMMER_IMPACT_TOP - HAMMER_START_TOP) * t / 256;
    }
    uint32_t effect_ms = age - STRIKE_IMPACT_MS;
    if (effect_ms < STRIKE_HOLD_MS) return HAMMER_IMPACT_TOP;

    uint32_t recover = effect_ms - STRIKE_HOLD_MS;
    uint32_t recover_ms = STRIKE_FADE_MS - STRIKE_HOLD_MS;
    int t = ease_in_out((int)(recover * 256u / recover_ms));
    int lift = (HAMMER_IMPACT_TOP - HAMMER_IDLE_TOP) * t / 256;
    int blended_bob = bob * (int)recover / (int)recover_ms;
    return HAMMER_IMPACT_TOP - lift + blended_bob;
}

/* Original blocky war hammer: gripped handle, outlined head, solid end caps. */
static void draw_hammer(kso_canvas_t *c, int cx, int top) {
    kso_fill_rect(c, cx - 2, top - 32, 5, 34, true);
    for (int y = top - 27; y < top - 5; y += 6) {
        kso_hline(c, cx - 2, y, 5, false);
    }

    kso_rect(c, cx - 18, top, 36, 14, true);
    kso_fill_rect(c, cx - 18, top, 7, 14, true);
    kso_fill_rect(c, cx + 11, top, 7, 14, true);
    kso_fill_rect(c, cx - 3, top - 2, 7, 18, true);
    kso_rect(c, cx - 9, top + 3, 18, 8, true);
    kso_fill_rect(c, cx - 15, top + 5, 2, 2, false);
    kso_fill_rect(c, cx + 13, top + 5, 2, 2, false);
}

/* Right-aligned unsigned decimal, no stdio and no heap. */
static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* Three-puff geometric cloud with a flat storm base. */
static void draw_cloud(kso_canvas_t *c, int cx, int top) {
    kso_fill_circle(c, cx, top + 11, 11, true);
    kso_fill_circle(c, cx - 13, top + 13, 8, true);
    kso_fill_circle(c, cx + 13, top + 14, 8, true);
    kso_fill_rect(c, cx - 20, top + 12, 41, 9, true);
}

/* Deterministic outlined buildings, roof antennas and sparse lit windows. */
static void draw_skyline(kso_canvas_t *c) {
    for (int x = 0, i = 0; x < (int)KSO_WIDTH; i++) {
        int w = 6 + (int)(hash32((uint32_t)i * 17u + 1u) & 3u);
        int h = 14 + (int)(hash32((uint32_t)i * 29u + 7u) % 21u);
        int top = GROUND_Y - h;
        kso_rect(c, x, top, w, h, true);
        if ((i & 1) == 0) {
            kso_vline(c, x + w / 2, top - 5, 5, true);
            kso_px(c, x + w / 2, top - 6, true);
        }
        for (int wx = x + 2; wx < x + w - 1; wx += 3) {
            for (int wy = top + 3; wy < GROUND_Y - 2; wy += 4) {
                uint32_t h32 = hash32((uint32_t)wx * 31u +
                                      (uint32_t)wy * 17u + (uint32_t)i);
                if ((h32 & 1u) == 0u) kso_fill_rect(c, wx, wy, 1, 2, true);
            }
        }
        x += w + 2;
    }
}

static void draw_drips(kso_canvas_t *c, uint32_t now_ms, int cloud_top) {
    for (int i = 0; i < 3; i++) {
        uint32_t phase = now_ms / 200u + (uint32_t)i * 8u;
        int dy = (kso_sin32(phase) + 127) * 5 / 254;
        kso_vline(c, 17 + i * 15, cloud_top + 25 + dy, 3, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = press_age(s);
    uint32_t effect_ms = 0u;
    bool struck = strike_effect(age, &effect_ms);

    kso_draw_text_centered(c, 32, 2, "HAMMER", true);
    kso_draw_text_centered(c, 32, 11, "STRIKE", true);
    kso_hline(c, 0, GROUND_Y, KSO_WIDTH, true);

    if (struck) {
        draw_bolt(c, 24, 58, effect_ms);
        shock_ring(c, 32, GROUND_Y, effect_ms);
        ground_cracks(c, effect_ms);
    }
    draw_hammer(c, 32, hammer_top(s, age));

    kso_draw_text(c, 2, 120, "WPM", true);
    draw_u32_right(c, 62, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = press_age(s);
    uint32_t effect_ms = 0u;
    bool struck = strike_effect(age, &effect_ms);
    int cloud_top = 18 + kso_sin32(s->now_ms / 500u) * 2 / 127;
    uint32_t total = s->left_presses + s->right_presses;

    kso_draw_text_centered(c, 32, 2, "STORM", true);
    draw_cloud(c, 32, cloud_top);
    draw_skyline(c);
    kso_hline(c, 0, GROUND_Y, KSO_WIDTH, true);

    if (struck) {
        draw_bolt(c, 24, cloud_top + 24, effect_ms);
    } else if (age < STRIKE_IMPACT_MS) {
        /* Charge drop accelerates (ease-in) into the bolt. */
        int t = ease_in((int)(age * 256u / STRIKE_IMPACT_MS));
        int charge_y = cloud_top + 24 + t * 18 / 256;
        kso_fill_rect(c, 32, charge_y, 2, 4, true);
    } else {
        draw_drips(c, s->now_ms, cloud_top);
    }

    kso_draw_text_centered(c, 32, 109, "TOTAL HITS", true);
    draw_u32_right(c, 62, 120, total);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
