// Animation: events
/*
 * PoC 53 — "Bolter" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: effects are sampled on key/status redraws, with no private
 * timer or stored particle state. Shot age comes from last_press_ms/now_ms;
 * the eight-round magazine and its timed refill come from the press counters.
 *
 * Motion: ease-out on the tracer, casing throw, recoil decay and magazine
 * refill; ease-in on the flash/smoke exits; Bayer dither for all fades.
 * HERO: the shot — the muzzle star blooms from a 2 px pip within 100 ms
 * (attack), then shrink-fades over 100 ms; the tracer rides an ease-out
 * curve with its tail sampling 100 ms behind (follow-through). SUPPORT:
 * casing and smoke puffs stagger 100 ms apart (caps 300/500 ms) behind the
 * flash. TEXTURE: the idle wisp between shots. Anticipation: muzzle effects
 * kick back 1-2 px on the press frame before easing home over 200 ms. All
 * beat durations are multiples of 100 ms.
 *
 * Left:  an original stubby, vent-ribbed barrel and angular receiver angled
 *        up from bottom-right. A press adds a muzzle star, rising tracer,
 *        parabolic casing and hash-placed smoke; a sine wisp sits between shots.
 * Right: a vertical eight-bolt magazine with timed refill, MAG/AMMO/KEY/WPM
 *        readouts, and total presses as the ROF counter.
 */
#include "oled_canvas.h"

#define MAG_SIZE             8u
#define SHOT_MS              900u
#define FLASH_MS             200u
#define TRACER_MS            500u
#define CASING_DELAY_MS      100u
#define CASING_MS            700u
#define RELOAD_DELAY_MS      200u
#define RELOAD_MS            1800u
#define RECOIL_MS            200u
#define MUZZLE_X             38
#define MUZZLE_Y             64

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits and fade-outs. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Original geometric bolt-round icon: pointed tip, broad body, split fins. */
static const uint8_t BOLT_ROUND[7] = {
    0x10, /* ...#... */
    0x38, /* ..###.. */
    0x7C, /* .#####. */
    0x7C, /* .#####. */
    0x38, /* ..###.. */
    0x28, /* ..#.#.. */
    0x44  /* .#...#. */
};

static uint32_t total_presses(const kso_state_t *s) {
    uint32_t left = s->left_presses;
    uint32_t right = s->right_presses;
    if (left > 0xFFFFFFFFu - right) return 0xFFFFFFFFu;
    return left + right;
}

static bool shot_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed >= SHOT_MS) return false;
    *age = elapsed;
    return true;
}

/* Decimal into buf (11 bytes); returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t value) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u);
    return buf + i;
}

/*
 * A nonzero remainder is a partially spent magazine. An exact nonzero
 * multiple is the just-emptied state: it stays empty briefly, then refills
 * one round at a time until RELOAD_MS has elapsed since the last shot.
 */
static uint32_t magazine_ammo(const kso_state_t *s, bool *reloading) {
    uint32_t used = (s->left_presses % MAG_SIZE + s->right_presses % MAG_SIZE) % MAG_SIZE;
    *reloading = false;
    if (used != 0u) return MAG_SIZE - used;
    if (s->left_presses == 0u && s->right_presses == 0u) return MAG_SIZE;
    if (s->last_press_ms == 0u) return MAG_SIZE;

    uint32_t age = s->now_ms - s->last_press_ms;
    if (age >= RELOAD_MS) return MAG_SIZE;
    *reloading = true;
    if (age <= RELOAD_DELAY_MS) return 0u;
    /* Ease-out refill: the spring seats rounds quickly, then gently. */
    int p = (int)((age - RELOAD_DELAY_MS) * 256u / (RELOAD_MS - RELOAD_DELAY_MS));
    return (uint32_t)ease_out(p) * MAG_SIZE / 256u;
}

/* Angular receiver, grip and trigger guard; all shapes are original. */
static void draw_receiver(kso_canvas_t *c) {
    kso_line(c, 45, 98, 54, 92, true);
    kso_line(c, 54, 92, 62, 97, true);
    kso_line(c, 62, 97, 62, 121, true);
    kso_line(c, 62, 121, 43, 121, true);
    kso_line(c, 43, 121, 43, 103, true);
    kso_line(c, 43, 103, 45, 98, true);

    kso_rect(c, 48, 99, 11, 9, true);
    kso_fill_rect(c, 50, 101, 7, 2, true);
    kso_line(c, 47, 112, 59, 118, true);
    kso_line(c, 47, 116, 55, 120, true);

    /* Raked grip and an open, geometric trigger guard. */
    kso_line(c, 52, 116, 48, 127, true);
    kso_line(c, 58, 116, 55, 127, true);
    kso_line(c, 48, 127, 55, 127, true);
    kso_line(c, 43, 108, 37, 112, true);
    kso_line(c, 37, 112, 39, 119, true);
    kso_line(c, 39, 119, 46, 119, true);
    kso_line(c, 43, 108, 46, 112, true);

    /* A small squared sight, deliberately unlike any existing gun sprite. */
    kso_line(c, 50, 92, 50, 86, true);
    kso_line(c, 50, 86, 55, 86, true);
    kso_px(c, 55, 85, true);
}

/* Stubby barrel pointing up-left, with four cross ribs and open vent gaps. */
static void draw_barrel(kso_canvas_t *c) {
    kso_line(c, 34, 66, 48, 98, true);
    kso_line(c, 42, 62, 56, 94, true);
    kso_line(c, 34, 66, 42, 62, true);
    kso_line(c, 48, 98, 56, 94, true);
    for (int i = 1; i <= 4; i++) {
        int cx = MUZZLE_X + 14 * i / 5;
        int cy = MUZZLE_Y + 32 * i / 5;
        kso_line(c, cx - 4, cy + 2, cx + 4, cy - 2, true);
    }
    kso_line(c, 33, 67, 36, 65, true);
    kso_line(c, 40, 61, 44, 59, true);
}

static void draw_gun(kso_canvas_t *c) {
    draw_barrel(c);
    draw_receiver(c);
}

/* Eight radial spokes make a compact star at the barrel tip. The star
 * blooms from a 2 px pip within 100 ms (attack), then shrink-fades through
 * the Bayer matrix; (rx, ry) is the recoil counter-move on the press frame. */
static void draw_muzzle_flash(kso_canvas_t *c, uint32_t age, uint32_t seed,
                              int rx, int ry) {
    if (age >= FLASH_MS) return;
    int mx = MUZZLE_X + rx;
    int my = MUZZLE_Y + ry;
    int outer;
    int opacity = 16;
    if (age < 100u) {
        outer = 2 + ease_out((int)(age * 256u / 100u)) * 6 / 256;
    } else {
        outer = 8 - ease_out((int)((age - 100u) * 256u / 100u)) * 4 / 256;
        opacity = 16 - ease_in((int)((age - 100u) * 256u / 100u)) * 16 / 256;
    }
    for (int i = 0; i < 8; i++) {
        uint32_t phase = (uint32_t)i * 4u + (seed & 3u);
        int dx = kso_sin32(phase);
        int dy = kso_sin32(phase + 8u);
        int x0 = mx + dx * 2 / 127;
        int y0 = my + dy * 2 / 127;
        int x1 = mx + dx * outer / 127;
        int y1 = my + dy * outer / 127;
        if (bayer_lit(x1, y1, opacity)) kso_line(c, x0, y0, x1, y1, true);
    }
    if (bayer_lit(mx, my, opacity)) {
        kso_fill_circle(c, mx, my, age < 100u ? 2 : 1, true);
    }
}

/* The tracer follows the barrel's up-left axis on an ease-out curve
 * (downrange drag); its tail samples the path 100 ms behind the head —
 * follow-through — and the whole round carries the recoil offset. */
static void draw_tracer(kso_canvas_t *c, uint32_t age, uint32_t seed,
                        int rx, int ry) {
    if (age >= TRACER_MS) return;
    int head_p = ease_out((int)(age * 256u / TRACER_MS));
    int head_x = MUZZLE_X + rx - head_p * 18 / 256;
    int head_y = 60 + ry - head_p * 52 / 256;
    uint32_t tail_age = age > 100u ? age - 100u : 0u;
    int tail_p = ease_out((int)(tail_age * 256u / TRACER_MS));
    int tail_x = MUZZLE_X + rx - tail_p * 18 / 256;
    int tail_y = 60 + ry - tail_p * 52 / 256;
    kso_line(c, tail_x, tail_y, head_x, head_y, true);
    kso_fill_rect(c, head_x - 1, head_y, 3, 2, true);

    uint32_t h = seed * 2654435761u + 97u;
    int spark = (int)((h >> 24) % 3u) - 1;
    kso_px(c, head_x + spark, head_y + 5, true);
}

/* A casing and three fading crumbs follow the same integer parabola. */
static void draw_casing(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    if (age < CASING_DELAY_MS || age >= CASING_DELAY_MS + CASING_MS) return;
    uint32_t t = age - CASING_DELAY_MS;
    for (int trail = 3; trail >= 0; trail--) {
        /* Support stagger: trail crumbs follow 100 ms apart (cap 300 ms). */
        uint32_t back = (uint32_t)trail * 100u;
        if (t < back) continue;
        uint32_t u = t - back;
        /* Ease-out horizontal throw against linear gravity: a true arc. */
        int x = 52 - ease_out((int)(u * 256u / CASING_MS)) * 34 / 256;
        int y = 98 - (int)(u * 80u / CASING_MS)
                   + (int)(u * u * 120u / (CASING_MS * CASING_MS));
        if (trail != 0) {
            kso_px(c, x, y, true);
            continue;
        }
        if (kso_sin32(u / 100u + seed) >= 0) {
            kso_fill_rect(c, x, y, 3, 2, true);
            kso_px(c, x + 1, y, false);
        } else {
            kso_fill_rect(c, x, y, 2, 3, true);
            kso_px(c, x, y + 1, false);
        }
    }
}

/* Sparse hash-placed puffs expand and drift after each shot.
 * SUPPORT layer: puffs stagger 100 ms apart (500 ms cap) and Bayer-fade
 * through their last 100 ms instead of vanishing on a hard frame. */
static void draw_shot_smoke(kso_canvas_t *c, uint32_t age, uint32_t seed,
                            int rx, int ry) {
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t delay = i * 100u;
        if (age < delay) continue;
        uint32_t t = age - delay;
        if (t >= 400u) continue;
        uint32_t h = seed * 2654435761u + (i + 1u) * 97u;
        int direction = (h & 1u) != 0u ? 1 : -1;
        int x = MUZZLE_X + rx + (int)((h >> 24) % 7u) - 3
                + direction * (int)(t / 100u);
        int y = 62 + ry - (int)(t * 30u / 400u) - (int)(i % 3u) * 2;
        int radius = 1 + (int)(t / 200u);
        int opacity = 16;
        if (t >= 300u) {
            opacity = 16 - ease_in((int)((t - 300u) * 256u / 100u)) * 16 / 256;
        }
        if (!bayer_lit(x, y, opacity)) continue;
        kso_px(c, x, y, true);
        if (t > 100u) {
            kso_px(c, x + radius, y, true);
            kso_px(c, x - radius, y + 1, true);
        }
        if (t > 200u) {
            kso_px(c, x, y - radius, true);
            if ((h & 0x100u) != 0u) kso_px(c, x + radius, y - radius + 1, true);
        }
    }
}

/* Between shots, two sine components bend a small wisp above the muzzle. */
static void draw_idle_smoke(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 6u; i++) {
        uint32_t phase = now_ms / 170u + i * 3u;
        int x = MUZZLE_X + kso_sin32(phase) * (2 + (int)i) / 127;
        int y = 60 - (int)i * 4 + kso_sin32(phase + 8u) * 2 / 127;
        kso_px(c, x, y, true);
        if ((i & 1u) == 0u) kso_px(c, x + 1, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = 0u;
    bool firing = shot_age(s, &age);
    uint32_t seed = total_presses(s);
    bool reloading = false;
    uint32_t ammo = magazine_ammo(s, &reloading);

    /* Anticipation + follow-through: on the press frame the muzzle effects
     * kick back 1-2 px (counter-move), then ease home over 200 ms while the
     * tracer launches — the gun body itself stays put as the eye's anchor. */
    int rx = 0;
    int ry = 0;
    if (firing && age < RECOIL_MS) {
        int kick = ease_out((int)((RECOIL_MS - age) * 256u / RECOIL_MS));
        rx = kick / 256;
        ry = kick / 128;
    }

    draw_gun(c);
    if (firing) {
        draw_shot_smoke(c, age, seed, rx, ry);
        draw_tracer(c, age, seed, rx, ry);
        draw_casing(c, age, seed);
        draw_muzzle_flash(c, age, seed, rx, ry);
    } else {
        draw_idle_smoke(c, s->now_ms);
    }

    kso_draw_text_centered(c, 32, 2, "BOLTER", true);
    kso_hline(c, 2, 12, 60, true);
    kso_hline(c, 2, 106, 28, true);
    const char *status = firing ? "FIRE" : (reloading ? (ammo == 0u ? "EMPTY" : "LOAD") : "READY");
    kso_draw_text(c, 2, 111, status, true);
    kso_draw_text(c, 2, 121, "MK I", true);
}

static void draw_magazine(kso_canvas_t *c, uint32_t ammo) {
    kso_round_rect(c, 3, 16, 28, 90, 4, true);
    kso_fill_rect(c, 2, 103, 30, 4, true);
    kso_hline(c, 7, 14, 5, true);
    kso_hline(c, 22, 14, 5, true);

    for (uint32_t i = 0; i < MAG_SIZE; i++) {
        int y = 20 + (int)i * 10;
        bool loaded = i >= MAG_SIZE - ammo;
        kso_rect(c, 9, y - 1, 14, 10, true);
        if (loaded) kso_blit_mask(c, 13, y, 7, 7, BOLT_ROUND, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bool reloading = false;
    uint32_t ammo = magazine_ammo(s, &reloading);
    char ammo_text[4] = {
        (char)('0' + ammo),
        '/',
        (char)('0' + MAG_SIZE),
        '\0'
    };
    char num[11];

    kso_draw_text_centered(c, 32, 2, "MAG", true);
    kso_hline(c, 2, 12, 60, true);
    draw_magazine(c, ammo);

    kso_draw_text(c, 36, 18, "AMMO", true);
    kso_draw_text(c, 36, 29, ammo_text, true);
    const char *status = reloading ? (ammo == 0u ? "EMPTY" : "LOAD") : "READY";
    kso_draw_text_centered(c, 48, 42, status, true);
    kso_hline(c, 35, 53, 27, true);

    kso_draw_text(c, 36, 58, "KEY", true);
    const char *key = s->last_key[0] != '\0' ? s->last_key : "---";
    kso_draw_marquee_centered(c, 35, 27, 69, key, 0u, true);
    kso_draw_text(c, 36, 84, "WPM", true);
    kso_draw_text_centered(c, 48, 95, fmt_u32(num, s->wpm), true);

    kso_hline(c, 2, 109, 60, true);
    kso_draw_text_centered(c, 32, 112, "ROF", true);
    kso_draw_text_centered(c, 32, 121, fmt_u32(num, total_presses(s)), true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
