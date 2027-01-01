// Animation: balanced
/*
 * PoC 930 — "Capacitor Flower" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the clock steps at 10 fps while active, 2 fps after 10 s
 * idle, and freezes after 60 s.  The reservoir is a stateless estimate from
 * the press count, WPM and press age: presses add charge, while age leaks it
 * away.  A full-charge event holds a bloom for 900 ms, then dumps the
 * reservoir; the right half draws one expanding, flashing ring for the bloom.
 *
 * Left:  two vertical, twelve-segment capacitor tubes fill bottom-to-top.
 *        A bright droplet follows the newest press into the center reservoir;
 *        L/R counters and WPM sit below the tubes.
 * Right: twelve radial line petals surround a clipped, scrolling last_key.
 *        Charge opens symmetry groups petal by petal; modifier bits add
 *        crossbars, forks, diamond edges, or a parallel stroke to each petal.
 *        The layer selects one-, two-, three-, or four-fold symmetry.
 *
 * Motion: HERO = the full-charge bloom (expanding ring + petal flare).
 *   SUPPORT = the charge droplet, tubes, petals. TEXTURE = floating dust.
 *   Easing: the bloom ring expands ease-out (fast burst, decelerating) and
 *   the droplet falls ease-in (gravity accelerates) instead of linear motion.
 *   Anticipation: the droplet forms and pulses at the inlet for the first
 *   100 ms before falling, and petals pull in 1 px during the first 100 ms
 *   of a bloom before flaring. Follow-through: a Bayer-dithered splash at
 *   the reservoir mouth for 100 ms after the droplet lands, and the bloom
 *   ring fades by Bayer density over its 900 ms life instead of a binary
 *   5 Hz flash. All durations are multiples of 100 ms.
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
static void cap_dither_line(kso_canvas_t *c, int x0, int y0, int x1, int y1, int level) {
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

#define CAP_MAX       120
#define CAP_SEGS      12
#define CAP_FRESH_MS  1800u
#define CAP_BLOOM_MS  900u
#define CAP_RESET_MS  1800u
#define CAP_DROP_MS   600u
#define CAP_IDLE_MS   10000u
#define CAP_SLEEP_MS  60000u

typedef struct {
    int level;
    uint32_t age;
    bool bloom;
} cap_charge_t;

/* Quantize relative time so the balanced cadence also freezes at sleep. */
static uint32_t cap_clock(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    if (age >= CAP_SLEEP_MS) return s->last_press_ms + CAP_SLEEP_MS;
    uint32_t step = age >= CAP_IDLE_MS ? 500u : 100u;
    return s->last_press_ms + (age - (age % step));
}

/* Small deterministic hash for fixed dust placement (no random state). */
static uint32_t cap_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* Unscaled charge: press phase + fresh-press energy + WPM - leakage. */
static int cap_raw_level(const kso_state_t *s, uint32_t presses, uint32_t age) {
    int level = (int)((presses % (uint32_t)CAP_SEGS) * 10u);
    if (((s->left_presses | s->right_presses) != 0u) && age < CAP_FRESH_MS) {
        level += (int)((CAP_FRESH_MS - age) / 18u);
    }
    level += (int)(s->wpm / 8u);
    level -= (int)(age / 120u);
    return level;
}

/* Return charge and whether this frame is inside a full-bloom event. */
static cap_charge_t cap_charge_for(const kso_state_t *s, uint32_t presses,
                                   uint32_t now) {
    cap_charge_t q;
    uint32_t age = now - s->last_press_ms;
    int raw = cap_raw_level(s, presses, age);
    bool active_full =
        (s->wpm >= 24u && age < CAP_FRESH_MS) ||
        (presses % (uint32_t)CAP_SEGS) == (uint32_t)(CAP_SEGS - 1);

    q.age = age;
    q.bloom = false;
    if (raw < 0) q.level = 0;
    else if (raw > CAP_MAX) q.level = CAP_MAX;
    else q.level = raw;

    if ((active_full || raw >= CAP_MAX) && age < CAP_BLOOM_MS) {
        q.level = CAP_MAX;
        q.bloom = true;
    } else if (active_full && age < CAP_RESET_MS) {
        q.level = 0;                 /* dump after the bloom */
    } else if (raw >= CAP_MAX) {
        q.level = 0;                 /* a later full reading also resets */
    }
    return q;
}

/* Unsigned decimal, no stdio and no persistent buffer. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* One tube: twelve outlined cells, with each cell filled from its bottom. */
static void cap_tube(kso_canvas_t *c, int x, int level) {
    kso_round_rect(c, x, 30, 14, 74, 3, true);
    kso_fill_rect(c, x + 5, 26, 4, 4, true);       /* capacitor terminal */
    for (int i = 0; i < CAP_SEGS; i++) {
        int bottom = 98 - i * 5;
        int local = level - i * 10;
        if (local < 0) local = 0;
        if (local > 10) local = 10;
        int h = (local * 4 + 9) / 10;              /* ceil, 0..4 pixels */
        kso_rect(c, x + 3, bottom - 3, 8, 4, true);
        if (h > 0) kso_fill_rect(c, x + 3, bottom - h + 1, 8, h, true);
    }
}

/* The newest press sends one bright drop down the center inlet.
 * Anticipation: the drop forms and pulses at the inlet for the first
 * 100 ms. It then falls with ease-in (gravity accelerates). Follow-through:
 * a Bayer-dithered splash at the reservoir mouth for 100 ms after landing. */
static void cap_droplet(kso_canvas_t *c, const kso_state_t *s, uint32_t age) {
    if ((s->left_presses | s->right_presses) == 0u) return;
    if (age < 100u) {
        /* anticipation: forming droplet pulses in place at the inlet */
        kso_fill_circle(c, 32, 17, 1 + (int)(age / 50u), true);
        return;
    }
    if (age < CAP_DROP_MS) {
        int fall = ease_in((int)((age - 100u) * 256u / (CAP_DROP_MS - 100u)));
        int y = 17 + fall * 68 / 256;
        int x = 32 + (kso_sin32(age / 100u) * 2) / 127;
        kso_fill_circle(c, x, y, 2, true);
        kso_px(c, x, y - 3, true);
        kso_px(c, x, y - 5, true);
        kso_px(c, x - 1, y - 7, true);
        return;
    }
    if (age < CAP_DROP_MS + 100u) {
        /* follow-through: splash at the reservoir mouth, Bayer-faded */
        int level = 16 - (int)((age - CAP_DROP_MS) * 16u / 100u);
        for (int dx = -4; dx <= 4; dx++) {
            if (dither_on(32 + dx, 84, level)) kso_px(c, 32 + dx, 84, true);
        }
    }
}

/* Midpoint-free polygon ring: all circular motion uses the SDK sine.
 * The bloom ring expands ease-out (fast burst, decelerating drift) and fades
 * by Bayer density over the bloom instead of a binary 5 Hz flash. */
static void cap_ring(kso_canvas_t *c, int cx, int cy, uint32_t age) {
    int eased = ease_out((int)(age * 256u / CAP_BLOOM_MS));
    int r = 5 + eased * 27 / 256;
    int level = 16 - (int)(age * 16u / CAP_BLOOM_MS);   /* 16 -> 0 fade */
    int px = cx + (kso_sin32(8u) * r) / 127;
    int py = cy + (kso_sin32(0u) * r) / 127;
    for (uint32_t i = 1u; i <= 32u; i++) {
        int x = cx + (kso_sin32(i + 8u) * r) / 127;
        int y = cy + (kso_sin32(i) * r) / 127;
        cap_dither_line(c, px, py, x, y, level);
        px = x;
        py = y;
    }
}

/* A radial petal; modifier bits add geometric stroke variations. */
static void cap_petal(kso_canvas_t *c, int cx, int cy, uint32_t phase,
                      int len, uint8_t mods) {
    int dx = kso_sin32(phase + 8u);                 /* cosine */
    int dy = kso_sin32(phase);                      /* sine */
    int x = cx + (dx * len) / 127;
    int y = cy + (dy * len) / 127;
    int mx = cx + (dx * len) / (127 * 2);
    int my = cy + (dy * len) / (127 * 2);
    int wx = (-dy) / 32;
    int wy = dx / 32;

    kso_line(c, cx, cy, x, y, true);
    if ((mods & KSO_MOD_CTRL) != 0u) {
        kso_line(c, x - wx, y - wy, x + wx, y + wy, true);
    }
    if ((mods & KSO_MOD_SHIFT) != 0u) {
        int spread = len / 3 + 1;
        int sx = (-dy) * spread / 127;
        int sy = dx * spread / 127;
        kso_line(c, mx, my, x + sx, y + sy, true);
        kso_line(c, mx, my, x - sx, y - sy, true);
    }
    if ((mods & KSO_MOD_ALT) != 0u) {
        int wide = len / 4 + 1;
        int ax = (-dy) * wide / 127;
        int ay = dx * wide / 127;
        kso_line(c, cx, cy, mx + ax, my + ay, true);
        kso_line(c, mx + ax, my + ay, x, y, true);
        kso_line(c, cx, cy, mx - ax, my - ay, true);
        kso_line(c, mx - ax, my - ay, x, y, true);
    }
    if ((mods & KSO_MOD_GUI) != 0u) {
        int ox = (-dy) / 64;
        int oy = dx / 64;
        kso_line(c, cx + ox, cy + oy, x + ox, y + oy, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = cap_clock(s);
    cap_charge_t left = cap_charge_for(s, s->left_presses, now);
    cap_charge_t right = cap_charge_for(s, s->right_presses, now);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";

    kso_draw_text_centered(c, 32, 2, "CAPACITOR", true);
    kso_draw_marquee_centered(c, 2, 60, 11, lname, now, true);
    kso_draw_text(c, 10, 20, "L", true);
    kso_draw_text(c, 46, 20, "R", true);

    cap_tube(c, 7, left.level);
    cap_tube(c, 43, right.level);

    /* Center reservoir averages the two tube charges. */
    int reservoir = (left.level + right.level) / 2;
    int h = reservoir * 12 / CAP_MAX;
    kso_round_rect(c, 26, 86, 12, 17, 3, true);
    if (h > 0) kso_fill_rect(c, 28, 100 - h, 8, h, true);
    cap_droplet(c, s, left.age);

    kso_hline(c, 2, 106, 60, true);
    kso_draw_text(c, 2, 110, "L", true);
    draw_u32(c, 10, 110, s->left_presses);
    kso_draw_text(c, 34, 110, "R", true);
    draw_u32(c, 42, 110, s->right_presses);
    kso_draw_text(c, 2, 121, "WPM", true);
    draw_u32(c, 26, 121, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = cap_clock(s);
    cap_charge_t charge = cap_charge_for(s, s->right_presses, now);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "KEY";
    const int cx = 32;
    const int cy = 58;
    uint32_t rot = (now / 160u) & 31u;
    uint32_t symmetry = 1u + (s->layer % 4u);

    kso_draw_text_centered(c, 32, 2, "CAP FLOWER", true);
    kso_draw_marquee_centered(c, 2, 60, 11, lname, now, true);

    /* Fixed hash placement, with a sine bob for a little floating dust.
     * TEXTURE layer: Bayer-gated so the dust stays subliminal. */
    for (int i = 0; i < 5; i++) {
        uint32_t h = cap_hash((uint32_t)i * 31u + s->right_presses);
        int x = 2 + (int)(h % 60u);
        int y = 19 + (int)((h >> 3) % 7u) +
                (kso_sin32(now / 200u + (uint32_t)i * 5u) / 64);
        if (dither_on(x, y, 6 + (int)(h & 3u))) kso_px(c, x, y, true);
    }

    /* Twelve petals; layer-controlled groups open together symmetrically. */
    for (int i = 0; i < CAP_SEGS; i++) {
        uint32_t group = (uint32_t)i % symmetry;
        int start = (int)(group * (uint32_t)CAP_MAX / symmetry);
        int span = CAP_MAX - start;
        int local = charge.level - start;
        if (local < 0) local = 0;
        if (local > span) local = span;
        int len = 2 + (local * 23) / span;
        /* Anticipation: petals pull in 1 px during the first 100 ms of a
         * bloom before flaring out with the ring. */
        if (charge.bloom && charge.age < 100u && len > 1) len -= 1;
        uint32_t phase = (uint32_t)i * 32u / (uint32_t)CAP_SEGS + rot;
        cap_petal(c, cx, cy, phase, len, s->mods);
    }

    if (charge.bloom) cap_ring(c, cx, cy, charge.age);

    /* Clear a hub after drawing petals, then clip the key text inside it. */
    kso_fill_rect(c, 17, 50, 30, 16, false);
    kso_rect(c, 17, 50, 30, 16, true);
    kso_draw_marquee_centered(c, 19, 26, 55, key, now, true);

    kso_rect(c, 4, 92, 56, 7, true);
    int fill = charge.level * 52 / CAP_MAX;
    if (fill > 0) kso_fill_rect(c, 6, 94, fill, 3, true);
    kso_draw_text(c, 2, 101, "CHG", true);
    draw_u32(c, 26, 101, (uint32_t)(charge.level * 100 / CAP_MAX));
    kso_draw_text(c, 52, 101, "%", true);
    kso_draw_text(c, 2, 111, "WPM", true);
    draw_u32(c, 26, 111, s->wpm);
    kso_draw_text_centered(c, 32, 120, "12 PETALS", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
