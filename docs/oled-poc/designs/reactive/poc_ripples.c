// Animation: balanced
/*
 * PoC 39 — "Keypress Ripples" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced: about 10 fps while active, 2 fps after 10 s idle, sleep after 60 s.
 * Four ring ages come from the latest press and WPM cadence, with no stored
 * history. CTRL bends rings into diamonds and SHIFT adds a second ring.
 *
 * Left:  a bright key drops into a bottom well; large rings clip at the edges.
 * Right: two seeded emitters cross into a lattice above a recency-pip column.
 *
 * Motion: HERO = the newest ring + the falling key (left) / the crossing
 *   lattice (right). SUPPORT = older rings, recency pips. TEXTURE = the well
 *   wave and emitter pulses (ambient sine loops).
 *   Easing: ring radius runs ease-out over the ripple life (fast burst,
 *   decelerating drift); the key drop runs ease-in (gravity accelerates).
 *   Anticipation: the key hovers and dips 1 px for the first 100 ms before
 *   falling. Follow-through: a Bayer-dithered splash crown appears at the
 *   well for 100 ms after the key lands, and older rings / recency pips fade
 *   by Bayer density instead of binary on/off.
 *   Stagger: ring cadence is quantized to 100 ms steps (100..500 ms, at the
 *   500 ms cap) so grouped rings reveal as a rhythm, not a flat event.
 *   All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* ---------- motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------- */

/* t in [0,256] -> [0,256]. Quarter-sine decelerate, linearly interpolated
 * between kso_sin32 table entries for full 256-step resolution. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    uint32_t ph = (uint32_t)t / 32u;
    uint32_t frac = (uint32_t)t % 32u;
    int a = kso_sin32(ph);
    int b = kso_sin32(ph + 1u);
    int s = a + ((b - a) * (int)frac) / 32;
    return (s * 256) / 127;
}

/* t in [0,256] -> [0,256]. Accelerate away (mirror of ease_out). */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* 4x4 Bayer ordered dither: simulates opacity levels 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return (int)BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < level;
}

/* Bresenham line with every pixel gated through the Bayer matrix. */
static void dither_line(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = -(y1 > y0 ? y1 - y0 : y0 - y1);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (dither_on(x0, y0, level)) kso_px(c, x0, y0, true);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

#define RIPPLE_LIFE_MS 1500u
#define RIPPLE_DROP_MS 300u
#define RIPPLE_RING_COUNT 4u
#define RIPPLE_SHIFT_GAP 3
#define LEFT_WELL_X 32
#define LEFT_WELL_Y 116
#define LEFT_RING_SPAN 128
#define RIGHT_LEFT_X 16
#define RIGHT_RIGHT_X 48
#define RIGHT_MID_X 32
#define RIGHT_EMITTER_Y 36
#define RIGHT_GAP_HALF 16
#define RIGHT_RING_SPAN 52

typedef struct {
    int cx;
    int cy;
    int radius;
    uint32_t phase;
} ripple_t;

static uint32_t hash32(uint32_t v) {
    return (v * 2654435761u + 97u) >> 24;
}

/* Five characters per word gives the average interval between keypresses.
 * Quantized to 100 ms frames in [100, 500] — the 500 ms stagger cap. */
static uint32_t cadence_ms(uint8_t wpm) {
    if (wpm == 0u) return 200u;
    uint32_t cadence = 12000u / (uint32_t)wpm;
    if (cadence < 100u) cadence = 100u;
    if (cadence > 500u) cadence = 500u;
    return (cadence + 50u) / 100u * 100u;
}

static int radius_for_age(uint32_t age, int span) {
    /* ease-out expansion: fast burst, decelerating drift */
    int eased = ease_out((int)(age * 256u / RIPPLE_LIFE_MS));
    return 2 + eased * (span - 2) / 256;
}

/* A closed 32-phase polygon. Phase + 8 supplies the cosine for y. Every
 * segment is drawn through the Bayer gate at `level` so older rings fade by
 * density. */
static void ring_polygon(kso_canvas_t *c, const ripple_t *ring, int radius,
                         bool diamond, int level) {
    int prev_x = 0;
    int prev_y = 0;
    for (uint32_t i = 0u; i <= 32u; i++) {
        uint32_t phase = ring->phase + i;
        int sx = kso_sin32(phase);
        int sy = kso_sin32(phase + 8u);
        int x;
        int y;
        if (diamond) {
            int ax = sx < 0 ? -sx : sx;
            int ay = sy < 0 ? -sy : sy;
            int scale = ax + ay;
            if (scale == 0) scale = 1;
            x = ring->cx + sx * radius / scale;
            y = ring->cy + sy * radius / scale;
        } else {
            x = ring->cx + sx * radius / 127;
            y = ring->cy + sy * radius / 127;
        }
        if (i == 0u) {
            prev_x = x;
            prev_y = y;
        } else {
            dither_line(c, prev_x, prev_y, x, y, level);
            prev_x = x;
            prev_y = y;
        }
    }
}

static void draw_ring(kso_canvas_t *c, const ripple_t *ring, uint8_t mods, int level) {
    bool diamond = (mods & KSO_MOD_CTRL) != 0u;
    ring_polygon(c, ring, ring->radius, diamond, level);
    if ((mods & KSO_MOD_SHIFT) != 0u) {
        ring_polygon(c, ring, ring->radius + RIPPLE_SHIFT_GAP, diamond, level);
    }
}

/* Binary-search integer square root for the small crossing radii used here. */
static int isqrt_small(uint32_t n) {
    int low = 0;
    int high = 128;
    while (low < high) {
        int mid = (low + high + 1) / 2;
        if ((uint32_t)(mid * mid) <= n) low = mid;
        else high = mid - 1;
    }
    return low;
}

static void crossing_pip(kso_canvas_t *c, int x, int y) {
    kso_px(c, x, y, true);
    kso_px(c, x - 1, y, true);
    kso_px(c, x + 1, y, true);
    kso_px(c, x, y - 1, true);
    kso_px(c, x, y + 1, true);
}

/* Equal-radius emitter rings intersect on the vertical midline. */
static void draw_crossings(kso_canvas_t *c, uint32_t age, uint32_t cadence, uint8_t mods) {
    if (age >= RIPPLE_LIFE_MS) return;
    int passes = (mods & KSO_MOD_SHIFT) != 0u ? 2 : 1;
    for (uint32_t i = 0u; i < RIPPLE_RING_COUNT; i++) {
        uint32_t ring_age = age + i * cadence;
        if (ring_age >= RIPPLE_LIFE_MS) continue;
        int base_radius = radius_for_age(ring_age, RIGHT_RING_SPAN);
        for (int pass = 0; pass < passes; pass++) {
            int radius = base_radius + pass * RIPPLE_SHIFT_GAP;
            int dy;
            if ((mods & KSO_MOD_CTRL) != 0u) {
                dy = radius - RIGHT_GAP_HALF;
                if (dy < 0) continue;
            } else {
                int remaining = radius * radius - RIGHT_GAP_HALF * RIGHT_GAP_HALF;
                if (remaining < 0) continue;
                dy = isqrt_small((uint32_t)remaining);
            }
            crossing_pip(c, RIGHT_MID_X, RIGHT_EMITTER_Y - dy);
            crossing_pip(c, RIGHT_MID_X, RIGHT_EMITTER_Y + dy);
        }
    }
}

static void draw_well(kso_canvas_t *c, uint32_t now_ms) {
    int prev_x = 8;
    int prev_y = LEFT_WELL_Y + kso_sin32(now_ms / 140u) / 42;
    for (int x = 12; x <= 56; x += 4) {
        int y = LEFT_WELL_Y + kso_sin32(now_ms / 140u + (uint32_t)x * 2u) / 42;
        kso_line(c, prev_x, prev_y, x, y, true);
        prev_x = x;
        prev_y = y;
    }
    kso_vline(c, 4, 106, 20, true);
    kso_vline(c, 59, 106, 20, true);
    kso_hline(c, 4, 125, 56, true);
    kso_hline(c, 2, 106, 8, true);
    kso_hline(c, 54, 106, 8, true);
}

static void draw_emitter(kso_canvas_t *c, int cx, uint32_t seed,
                         const char *label, uint32_t now_ms) {
    uint32_t phase = now_ms / 90u + hash32(seed);
    int radius = kso_sin32(phase) > 0 ? 3 : 2;
    kso_fill_circle(c, cx, RIGHT_EMITTER_Y, radius, true);
    kso_fill_rect(c, cx - 3, 43, 7, 9, false);
    kso_draw_text_centered(c, cx, 44, label, true);
}

static void draw_recency(kso_canvas_t *c, uint32_t age, uint32_t cadence) {
    kso_fill_rect(c, 0, 90, 64, 38, false);
    kso_draw_text_centered(c, 32, 92, "RECENCY", true);
    kso_vline(c, 32, 103, 23, true);
    for (uint32_t i = 0u; i < 5u; i++) {
        int y = 103 + (int)i * 5;
        int half = 1;
        int level = 16;
        if (age < RIPPLE_LIFE_MS) {
            uint32_t pip_age = age + i * cadence;
            if (pip_age < RIPPLE_LIFE_MS) {
                int left = (int)((RIPPLE_LIFE_MS - pip_age) * 10u / RIPPLE_LIFE_MS);
                half = 2 + left;
                level = 6 + left;      /* fades by density as the pip ages */
            } else {
                level = 4;             /* expired pip: sparse ghost tick */
            }
        }
        for (int dx = -half; dx <= half; dx++) {
            if (dither_on(32 + dx, y, level)) kso_px(c, 32 + dx, y, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t cadence = cadence_ms(s->wpm);
    if (age < RIPPLE_LIFE_MS) {
        for (uint32_t i = 0u; i < RIPPLE_RING_COUNT; i++) {
            uint32_t ring_age = age + i * cadence;
            if (ring_age >= RIPPLE_LIFE_MS) continue;
            ripple_t ring;
            ring.cx = LEFT_WELL_X;
            ring.cy = LEFT_WELL_Y;
            ring.radius = radius_for_age(ring_age, LEFT_RING_SPAN);
            ring.phase = hash32(s->left_presses + i * 23u) & 31u;
            /* older rings fade by Bayer density (16 -> 4 over the life) */
            int level = 16 - (int)(ring_age * 12u / RIPPLE_LIFE_MS);
            draw_ring(c, &ring, s->mods, level);
        }
        if (age < RIPPLE_DROP_MS) {
            /* Anticipation: the key hovers and dips 1 px for the first
             * 100 ms, then falls with ease-in (gravity accelerates it). */
            int y;
            if (age < 100u) {
                y = 58 + (int)(age / 50u);           /* 58 -> 59 dip */
            } else {
                int fall = ease_in((int)((age - 100u) * 256u / (RIPPLE_DROP_MS - 100u)));
                y = 59 + fall * 53 / 256;            /* 59 -> 112 */
            }
            kso_fill_rect(c, LEFT_WELL_X - 1, y, 3, 3, true);
            kso_px(c, LEFT_WELL_X, y + 4, true);
            kso_px(c, LEFT_WELL_X, y + 6, true);
        } else if (age < RIPPLE_DROP_MS + 100u) {
            /* follow-through: splash crown at the well for 100 ms after the
             * key lands, fading by Bayer density */
            int level = 16 - (int)((age - RIPPLE_DROP_MS) * 16u / 100u);
            for (int dx = -3; dx <= 3; dx++) {
                if (dither_on(LEFT_WELL_X + dx, LEFT_WELL_Y - 2, level)) {
                    kso_px(c, LEFT_WELL_X + dx, LEFT_WELL_Y - 2, true);
                }
                if (dither_on(LEFT_WELL_X + dx, LEFT_WELL_Y - 3, level / 2)) {
                    kso_px(c, LEFT_WELL_X + dx, LEFT_WELL_Y - 3, true);
                }
            }
        }
    }

    draw_well(c, s->now_ms);

    /* Keep the key label readable while rings clip against its lower edge. */
    kso_fill_rect(c, 0, 0, 64, 25, false);
    kso_draw_text_centered(c, 32, 3, "KEYPRESS", true);
    const char *key = s->last_key[0] ? s->last_key : "READY";
    kso_draw_marquee_centered(c, 2, 60, 14, key, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t cadence = cadence_ms(s->wpm);
    if (age < RIPPLE_LIFE_MS) {
        for (uint32_t emitter = 0u; emitter < 2u; emitter++) {
            uint32_t seed = emitter == 0u ? s->left_presses : s->right_presses;
            int cx = emitter == 0u ? RIGHT_LEFT_X : RIGHT_RIGHT_X;
            for (uint32_t i = 0u; i < RIPPLE_RING_COUNT; i++) {
                uint32_t ring_age = age + i * cadence;
                if (ring_age >= RIPPLE_LIFE_MS) continue;
                ripple_t ring;
                ring.cx = cx;
                ring.cy = RIGHT_EMITTER_Y;
                ring.radius = radius_for_age(ring_age, RIGHT_RING_SPAN);
                ring.phase = hash32(seed + i * 23u + emitter * 11u) & 31u;
                int level = 16 - (int)(ring_age * 12u / RIPPLE_LIFE_MS);
                draw_ring(c, &ring, s->mods, level);
            }
        }
        draw_crossings(c, age, cadence, s->mods);
    }

    draw_emitter(c, RIGHT_LEFT_X, s->left_presses, "L", s->now_ms);
    draw_emitter(c, RIGHT_RIGHT_X, s->right_presses, "R", s->now_ms);
    draw_recency(c, age, cadence);

    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_draw_text_centered(c, 32, 2, "RIPPLE LAB", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
