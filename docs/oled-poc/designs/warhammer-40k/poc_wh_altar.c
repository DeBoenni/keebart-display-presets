// Animation: balanced
/*
 * PoC 56 — "Skull Altar" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and
 * sleep after 60 s. Every pixel is derived from the state snapshot; there
 * is no persistent simulation state. WPM and a recent press stoke the
 * flames, while the central skull's sockets breathe with animated dither.
 * The rounded skulls, candle crown, and bookmark plinth are original
 * geometric pixel art rather than franchise sprites or insignia.
 *
 * Motion: ease-out family (quarter-sine via kso_sin32) drives the press
 * flare and the incense rise; ease-in drives the smoke fade-out;
 * ease-in-out shapes the sway arcs. HERO: the press flare — candle flames
 * and skull socket glow, with a 1-frame (100 ms) anticipation dip before
 * the surge and an eased 1400 ms decay. SUPPORT: candles ignite staggered
 * 100 ms apart (cap 500 ms). TEXTURE: incense smoke on eased arcs with
 * Bayer-dithered fades, sampled 100 ms late so it settles after the hero
 * (follow-through). Beat durations are multiples of 100 ms; ambient
 * flicker oscillators are continuous loops, exempt from quantization.
 *
 * Left:  six skulls at varied sizes pile onto a stepped plinth. Two candles
 *        flank the pile, with sine-swayed flames and rising incense wisps.
 * Right: one large skull wears a three-candle crown. Its eye sockets pulse
 *        with dither, and a MEMENTO marquee sits below the altar.
 */
#include "oled_canvas.h"

#define ALTAR_FLARE_MS 1400u
#define ALTAR_SMOKE_COUNT 10u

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

/* Ease-in-out (symmetric): for repositions and arc envelopes. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    if (t < 128) return ease_in(t * 2) / 2;
    return 128 + ease_out((t - 128) * 2) / 2;
}

/* Deterministic hash for placement and flicker; no random device state. */
static uint32_t altar_hash(uint32_t n) {
    return n * 2654435761u + 97u;
}

/* Typing energy 0..8: WPM supplies a base and a fresh press adds a flare.
 * lag_ms samples the flare envelope late so support/texture layers settle
 * one frame (100 ms) after the hero — follow-through. */
static int altar_energy(const kso_state_t *s, uint32_t lag_ms) {
    int energy = (int)(s->wpm / 16u);
    uint32_t age = s->now_ms - s->last_press_ms - lag_ms;

    if (energy > 5) energy = 5;
    if (s->last_press_ms != 0u && age < ALTAR_FLARE_MS) {
        /* 100 ms eased attack, then an ease-out decay: the flare peaks one
         * frame after the press (the anticipation dip lives in altar_flame). */
        int attack = age < 100u ? ease_out((int)(age * 256u / 100u)) : 256;
        int decay = ease_out((int)((ALTAR_FLARE_MS - age) * 256u / ALTAR_FLARE_MS));
        energy += 2 + (attack * decay / 256) / 64;
    }
    if (energy > 8) energy = 8;
    return energy;
}

/* checkerboard light inside a cleared socket, with a press-driven core */
static void altar_socket_glow(kso_canvas_t *c, int cx, int cy, int radius,
                              uint32_t now_ms, int energy, uint32_t seed) {
    uint32_t tick = now_ms / 100u;
    int wave = (kso_sin32(now_ms / 150u + seed) + 127) / 254;
    int density = 38 + wave * 32 + energy * 6;
    if (density > 94) density = 94;
    /* Bayer-quantized opacity: the breathing glow fades in 4x4 steps. */
    int opacity = density * 16 / 100;

    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) {
            int d2 = dx * dx + dy * dy;
            bool checker;
            if (d2 > radius * radius) continue;
            checker = ((dx + dy + 16 + (int)(tick & 1u)) & 1) == 0;
            /* Ordered Bayer dither replaces the hash threshold so the
             * socket breath fades through discrete opacity steps. */
            if (checker && bayer_lit(cx + dx, cy + dy, opacity)) {
                kso_px(c, cx + dx, cy + dy, true);
            }
            if (energy >= 6 && d2 <= 1) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Original rounded skull glyph: cranium, jaw, socket cutouts, and teeth. */
static void altar_skull(kso_canvas_t *c, int cx, int cy, int r,
                        uint32_t now_ms, int energy, bool glow, uint32_t seed) {
    int jaw_y = cy + r / 2;
    int jaw_w = 2 * r - 2;
    int jaw_h = r + 2;
    int socket_r = r >= 12 ? 4 : (r >= 7 ? 2 : 1);
    int socket_dx = r >= 12 ? (r * 2) / 5 : r / 2;
    int socket_y = cy - r / 5;
    int mouth_x = cx - r + 4;
    int mouth_y = jaw_y + jaw_h - 5;
    int mouth_w = 2 * r - 7;

    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_round_rect(c, cx - r + 1, jaw_y, jaw_w, jaw_h, 2, true);

    if (r >= 12) {
        /* Angular brow and cheek cuts keep the large glyph severe, not cute. */
        kso_line(c, cx - r + 3, cy - 7, cx - 4, cy - 10, false);
        kso_line(c, cx + r - 3, cy - 7, cx + 4, cy - 10, false);
        kso_line(c, cx - r + 2, cy + 3, cx - r + 5, cy + 9, false);
        kso_line(c, cx + r - 2, cy + 3, cx + r - 5, cy + 9, false);
    }

    kso_fill_circle(c, cx - socket_dx, socket_y, socket_r, false);
    kso_fill_circle(c, cx + socket_dx, socket_y, socket_r, false);
    kso_fill_rect(c, cx - 1, cy + r / 2, 3, 2 + r / 6, false);

    /* A dark mouth with separate light teeth reads at every pile size. */
    kso_fill_rect(c, mouth_x, mouth_y, mouth_w, 3, false);
    for (int x = mouth_x; x < mouth_x + mouth_w; x += 3) {
        kso_vline(c, x, mouth_y, 3, true);
    }

    if (glow) {
        altar_socket_glow(c, cx - socket_dx, socket_y, socket_r,
                          now_ms, energy, seed);
        altar_socket_glow(c, cx + socket_dx, socket_y, socket_r,
                          now_ms, energy, seed + 7u);
    }
}

/* Original 16x16 solid skull silhouette, row-major MSB-first 1bpp.
 * Features are cut out below so overlapping pile glyphs stay legible. */
static const uint8_t ALTAR_SMALL_SKULL[16][2] = {
    {0x07, 0xe0}, {0x1f, 0xf8}, {0x3f, 0xfc}, {0x7f, 0xfe},
    {0x7f, 0xfe}, {0x7f, 0xfe}, {0x7f, 0xfe}, {0x7f, 0xfe},
    {0x3f, 0xfc}, {0x3f, 0xfc}, {0x1f, 0xf8}, {0x1f, 0xf8},
    {0x0f, 0xf0}, {0x0f, 0xf0}, {0x07, 0xe0}, {0x03, 0xc0}
};

static void altar_small_skull(kso_canvas_t *c, int x, int y,
                              uint32_t now_ms, int energy, bool glow,
                              uint32_t seed) {
    kso_blit_mask(c, x, y, 16, 16, ALTAR_SMALL_SKULL[0], true);
    kso_fill_circle(c, x + 5, y + 6, 2, false);
    kso_fill_circle(c, x + 10, y + 6, 2, false);
    kso_fill_rect(c, x + 7, y + 9, 2, 2, false);
    kso_fill_rect(c, x + 4, y + 11, 8, 3, false);
    for (int i = 0; i < 4; i++) {
        kso_vline(c, x + 4 + i * 2, y + 11, 3, true);
    }
    if (glow) {
        altar_socket_glow(c, x + 5, y + 6, 2, now_ms, energy, seed);
        altar_socket_glow(c, x + 10, y + 6, 2, now_ms, energy, seed + 7u);
    }
}

/* A hollow teardrop flame; boost is integer typing energy only.
 * dip is the 1-frame (100 ms) anticipation counter-move before a flare. */
static void altar_flame(kso_canvas_t *c, int cx, int base_y,
                        uint32_t now_ms, int boost, uint32_t seed, bool dip) {
    int h = 12 + boost +
            (kso_sin32(now_ms / 95u + seed) * 2) / 127 +
            (kso_sin32(now_ms / 53u + seed + 11u) * 2) / 127;
    uint32_t flick;
    int tip_x;

    if (dip) h -= 1;   /* anticipation: crouch 1 px before surging up */
    if (h < 8) h = 8;
    if (h > 22) h = 22;
    for (int row = 0; row < h; row++) {
        int half = (h - row) * 3 / h;
        int sway = (kso_sin32(now_ms / 78u + (uint32_t)row * 2u + seed) *
                    (row + 2)) / (h * 24);
        kso_hline(c, cx + sway - half, base_y - row, 2 * half + 1, true);
    }
    /* Clear the inner rows after the silhouette, leaving a bright rim. */
    for (int row = 3; row < h - 2; row++) {
        int half = (h - row) * 3 / h;
        int sway;
        int core;
        if (half <= 1) continue;
        sway = (kso_sin32(now_ms / 78u + (uint32_t)row * 2u + seed) *
                (row + 2)) / (h * 24);
        core = half - 1;
        kso_hline(c, cx + sway - core, base_y - row, 2 * core + 1, false);
    }
    kso_fill_rect(c, cx - 2, base_y - 2, 5, 3, true);

    flick = altar_hash(now_ms / 75u + seed * 19u);
    tip_x = cx + (kso_sin32(now_ms / 61u + seed) * 2) / 127;
    if ((flick & 7u) < (uint32_t)(2 + boost)) {
        kso_px(c, tip_x, base_y - h, true);
    }
    if ((flick & 8u) != 0u) kso_px(c, cx + 3, base_y - 5, false);
}

/* Candle body, wax drips, wick, and its independently phased flame. */
static void altar_candle(kso_canvas_t *c, int cx, int top_y, int body_h,
                         uint32_t now_ms, int energy, uint32_t seed, bool dip) {
    kso_fill_rect(c, cx - 2, top_y, 5, body_h, true);
    kso_hline(c, cx - 3, top_y, 7, true);
    kso_hline(c, cx - 3, top_y + body_h, 7, true);
    kso_fill_rect(c, cx - 3, top_y + 2, 2, 5, true);
    kso_fill_rect(c, cx + 2, top_y + 5, 2, 3, true);
    kso_vline(c, cx + 1, top_y + 4, body_h - 7, false);
    kso_vline(c, cx, top_y - 4, 4, true);
    altar_flame(c, cx, top_y - 4, now_ms, energy, seed, dip);
}

/* Two dotted strands per incense source; age wraps deterministically.
 * TEXTURE layer: eased rise, sine arc sway with an eased amplitude
 * envelope, and a Bayer-dithered fade-out (ease-in exit). */
static void altar_smoke(kso_canvas_t *c, int cx, int base_y, int height,
                        uint32_t now_ms, int energy, uint32_t seed) {
    for (uint32_t strand = 0; strand < 2u; strand++) {
        for (uint32_t i = 0; i < ALTAR_SMOKE_COUNT; i++) {
            uint32_t h = altar_hash(seed + strand * 31u + i * 47u);
            uint32_t span = (uint32_t)height + (h & 3u);
            uint32_t rate = 100u + ((h >> 8) & 1u) * 100u;
            uint32_t age = (now_ms / rate + i * 4u + (h & 15u)) % span;
            /* Ease-out rise: puffs decelerate as they climb. */
            int rise = ease_out((int)(age * 256u / span)) * (int)span / 256;
            int y = base_y - rise;
            int spread = 1 + rise / 9 + energy / 4;
            /* Arc: perpendicular sine sway, amplitude eased in and out. */
            int arc_env = ease_in_out(rise * 256 / (int)span);
            int drift = (kso_sin32(now_ms / 160u + age * 2u + seed +
                                   strand * 9u) * spread * arc_env) / (127 * 256);
            int x = cx + drift + (strand == 0u ? -2 : 2);
            /* Ease-in fade-out through the Bayer matrix, not a hard blink. */
            int opacity = 16 - ease_in((int)(age * 256u / span)) * 16 / 256;
            if (bayer_lit(x, y, opacity)) {
                kso_px(c, x, y, true);
                if ((i & 3u) == 0u || energy >= 6) kso_px(c, x + 1, y, true);
            }
        }
    }
}

/* Stepped bookmark plinth with a short central ribbon tail. */
static void altar_plinth(kso_canvas_t *c, int y) {
    kso_fill_rect(c, 7, y, 50, 4, true);
    kso_hline(c, 4, y + 4, 56, true);
    kso_rect(c, 3, y + 5, 58, 8, true);
    kso_hline(c, 8, y + 8, 48, false);
    for (int x = 10; x < 55; x += 6) kso_vline(c, x, y + 6, 5, true);
    kso_fill_rect(c, 29, y + 10, 7, 3, true);
    kso_vline(c, 32, y + 5, 8, false);
    kso_px(c, 32, y + 13, true);
}

static void altar_dais(kso_canvas_t *c, int y) {
    kso_fill_rect(c, 11, y, 42, 3, true);
    kso_hline(c, 7, y + 3, 50, true);
    kso_hline(c, 12, y + 5, 40, true);
    for (int x = 14; x < 52; x += 6) kso_px(c, x, y + 4, true);
}

static void altar_wpm(kso_canvas_t *c, int y, uint8_t wpm) {
    char text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text_centered(c, 32, y, text, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int energy = altar_energy(s, 0u);
    /* Follow-through: incense samples the flare one frame (100 ms) late. */
    int smoke_energy = altar_energy(s, 100u);
    uint32_t press_age = s->last_press_ms != 0u ? now - s->last_press_ms
                                                : 0xFFFFFFFFu;

    altar_smoke(c, 5, 54, 40, now, smoke_energy, 3u);
    altar_smoke(c, 59, 54, 40, now, smoke_energy, 17u);
    /* Support stagger: the flanking candles ignite 100 ms apart, each with
     * its own 1-frame anticipation dip before the flare reaches it. */
    altar_candle(c, 5, 62, 25, now, energy, 5u, press_age < 100u);
    altar_candle(c, 59, 62, 25, now, altar_energy(s, 100u), 29u,
                 press_age >= 100u && press_age < 200u);
    altar_plinth(c, 106);

    /* Back row first, then the smaller front glyphs overlap it naturally. */
    altar_skull(c, 32, 75, 8, now, energy, false, 41u);
    altar_small_skull(c, 11, 70, now, energy, false, 7u);
    altar_small_skull(c, 38, 70, now, energy, false, 13u);
    altar_skull(c, 18, 93, 6, now, energy, false, 19u);
    altar_skull(c, 32, 94, 7, now, energy, energy > 0, 23u);
    altar_small_skull(c, 42, 89, now, energy, energy >= 5, 31u);

    kso_draw_text_centered(c, 32, 2, "RELIQUARY", true);
    altar_wpm(c, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int energy = altar_energy(s, 0u);
    int smoke_energy = altar_energy(s, 100u);
    uint32_t press_age = s->last_press_ms != 0u ? now - s->last_press_ms
                                                : 0xFFFFFFFFu;

    altar_smoke(c, 32, 28, 20, now, smoke_energy, 47u);
    altar_dais(c, 93);
    /* The center candle is taller; all three share the same crown baseline.
     * Support stagger: crown candles ignite 100 ms apart, left to right
     * (300 ms total, within the 500 ms cap), each with an anticipation dip. */
    altar_candle(c, 17, 37, 11, now, energy / 2, 51u, press_age < 100u);
    altar_candle(c, 32, 34, 14, now, altar_energy(s, 100u) / 2, 59u,
                 press_age >= 100u && press_age < 200u);
    altar_candle(c, 47, 37, 11, now, altar_energy(s, 200u) / 2, 67u,
                 press_age >= 200u && press_age < 300u);
    altar_skull(c, 32, 65, 17, now, energy, true, 71u);

    kso_draw_text_centered(c, 32, 2, "VENERATE", true);
    kso_hline(c, 4, 101, 56, true);
    kso_draw_marquee_centered(c, 2, 60, 105, "MEMENTO", now, true);
    kso_hline(c, 4, 114, 56, true);
    altar_wpm(c, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
