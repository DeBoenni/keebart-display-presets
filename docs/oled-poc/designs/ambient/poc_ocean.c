// Animation: balanced
/*
 * PoC 6 — "Ocean" (OLED 64x128, Sofle Choc Pro).
 *
 * An ocean scene split across the two halves, deterministic from now_ms.
 * Balanced mode: ~10 fps while active, throttles when idle. Wave height,
 * bubble rise speed, fish/sub speed all scale with typing energy (wpm +
 * recency), so the sea calms down when you stop typing — same trick as the
 * "Ocean Dream" QMK animation whose waves get rougher with WPM.
 *
 * Left:  sky with blinking sun + drifting cloud, two sine wave lines, a
 *        sailboat bobbing on the surface, and below the waterline rising
 *        bubbles, a small fish school and swaying kelp.
 * Right: underwater view: surface line + god rays, a school of fish
 *        swimming across, a submarine with a periscope (blowing bubbles)
 *        cruising the other way, ambient bubbles, kelp, and a WPM/depth
 *        readout (depth = total keypresses).
 *
 * Motion: (docs/oled-poc/MOTION_SPEC.md, "Premium Minimal")
 *   Easing: typing energy decays on an ease_out curve (fast attack, gentle
 *     2500ms tail); fish schools and the submarine swim ease_in_out legs —
 *     they decelerate into each turn and accelerate out, with a 1px
 *     anticipation counter-move on the first frame of every leg.
 *   Layers: HERO = the submarine crossing (right) / the sailboat riding the
 *     swell (left); SUPPORT = the fish schools (eased legs + counter-move
 *     turns) and bubbles, which Bayer-fade within 8px of the surface;
 *     TEXTURE = waves, kelp, god rays, the sun (Bayer-pulsed rays instead
 *     of a binary blink) and the drifting cloud.
 *   Restraint: wave/kelp/cloud drift stay sinusoidal or linear-continuous
 *     (spec-exempt loops); telemetry stays linear.
 *   Timing: wave sines 130/310->100/300ms, bubble tick 50->100ms, wobble
 *     260->300ms, school/sub tick 45->100ms, kelp 420->400ms, propeller
 *     150->100ms — all multiples of 100ms.
 */
#include "oled_canvas.h"

/* --- Motion helpers (docs/oled-poc/MOTION_SPEC.md) ---------------------- */

/* 4x4 Bayer ordered-dither matrix: simulates opacity levels 0..16 on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Ordered-dither test: pixel (x,y) lights when its Bayer threshold < level. */
static inline bool bayer_on(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* Ease-out (decelerate into rest): t in [0,256] -> [0,256]. */
static inline int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Ease-in (accelerate away): t in [0,256] -> [0,256]. */

/* Ease-in-out (symmetric): t in [0,256] -> [0,256]. */
static inline int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)((t * 16) / 256 + 8u)) * 128) / 127;
}

/* Typing energy 0..8 from wpm + recency; the recency bloom decays on an
 * ease_out curve (fast attack, gentle 2500ms tail) instead of a linear ramp. */
static int energy_of(const kso_state_t *s) {
    int e = (int)s->wpm / 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 2500u) {
            int p = (int)(since * 256u / 2500u);
            e += 6 * (256 - ease_out(p)) / 256;
        }
    }
    if (e > 8) e = 8;
    return e;
}

/* Two overlapping travelling sines; y around y_base with amplitude amp. */
static int wave_y(int x, uint32_t now_ms, int y_base, int amp, uint32_t phase) {
    int y = y_base
          + (kso_sin32(now_ms / 100u + (uint32_t)x * 2u + phase) * amp) / 127
          + (kso_sin32(now_ms / 300u + (uint32_t)x + phase * 2u) * (amp / 2)) / 127;
    return y;
}

/* Bubble: thin ring, r=1 is a plus shape, r=2 an 8-pixel ring, plotted
 * through the Bayer matrix so bubbles can fade near the surface. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, int level) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 >= r * r - r && bayer_on(cx + dx, cy + dy, level))
                kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Rising bubbles between y0..y1, wobbling sideways, faster when typing.
 * Linear rise is kept on purpose (buoyant continuous loop, spec-exempt);
 * each bubble Bayer-fades within 8px of the surface (follow-through). */
static void bubbles(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                    int count, uint32_t seed_base) {
    int span = y1 - y0;
    if (span <= 0) return;
    uint32_t tick = (s->now_ms / 100u) % 100000u;      /* quantized */
    int speed = 1 + (int)s->wpm / 30;
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 2654435761u + seed_base;
        int x0 = (int)((n >> 24) % 60u) + 2;
        int rise = 1 + (int)((n >> 20) & 3u);
        int y = y1 - (int)((tick * (uint32_t)(speed + rise) + (n & 0xFFFFu) * 7u) %
                           (uint32_t)span);
        int wob = (kso_sin32(s->now_ms / 300u + (uint32_t)i * 9u) * 2) / 127;
        int r = ((n >> 16) & 1u) ? 2 : 1;
        int level = 16;
        if (y < y0 + 8) level = (y - y0) * 2;          /* surface fade */
        ring(c, x0 + wob, y, r, level);
    }
}

/* Procedural fish, ~10x5 px, facing dir (+1 right / -1 left), eye skipped. */
static void fish(kso_canvas_t *c, int cx, int cy, int dir) {
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -3; dx <= 3; dx++) {
            if (dx * dx * 4 + dy * dy * 9 > 36) continue;
            if (dx == dir * 2 && dy == -1) continue;   /* eye */
            kso_px(c, cx + dx, cy + dy, true);
        }
    }
    for (int k = 0; k < 3; k++) {                        /* tail triangle */
        int x = cx - dir * (4 + k);
        int span = 2 - k;
        for (int y = -span; y <= span; y++) kso_px(c, x, cy + y, true);
    }
}

/* A school swimming across the screen between y0..y1 on eased legs:
 * ease_in_out per leg (decelerate into each turn, accelerate out) plus a
 * 1px anticipation counter-move on the first frame of each leg. */
static void school(kso_canvas_t *c, const kso_state_t *s, int y0, int y1,
                   int count, int dir, uint32_t seed_base) {
    int span = y1 - y0;
    if (span <= 0) return;
    uint32_t tick = (s->now_ms / 100u) % 100000u;      /* quantized */
    int spd = 1 + (int)s->wpm / 20;
    int travel = (int)KSO_WIDTH + 20;                    /* swim path incl. margins */
    for (int i = 0; i < count; i++) {
        uint32_t n = (uint32_t)i * 748796421u + seed_base;
        uint32_t q = (tick * (uint32_t)spd + (n % (uint32_t)(travel * 2))) %
                     (uint32_t)(travel * 2);
        bool leg = q < (uint32_t)travel;
        int p = (int)((leg ? q : q - (uint32_t)travel) * 256u / (uint32_t)travel);
        int e = ease_in_out(p);
        int x, d = dir;
        if (leg) x = travel * e / 256 - 10;
        else { x = travel - travel * e / 256 - 10; d = -dir; }
        if (p < 13) x += leg ? -1 : 1;   /* anticipation counter-move */
        int y = y0 + (int)((n >> 8) % (uint32_t)span)
              + (kso_sin32(s->now_ms / 300u + (uint32_t)i * 7u) * 2) / 127;
        fish(c, x, y, d);
    }
}

/* Kelp strand: a swaying vertical line growing up from (base_x, base_y). */
static void kelp(kso_canvas_t *c, const kso_state_t *s, int base_x, int base_y,
                 int len, uint32_t seed) {
    for (int t = 0; t < len; t++) {
        int sway = (kso_sin32(s->now_ms / 400u + seed + (uint32_t)t * 3u) *
                    (2 + t / 4)) / 127;
        kso_px(c, base_x + sway, base_y - t, true);
    }
}

/* Sailboat centred at bx, floating on the wave at bx. */
static void boat(kso_canvas_t *c, const kso_state_t *s, int bx, int y_base, int amp) {
    int wy = wave_y(bx, s->now_ms, y_base, amp, 0u);
    int wl = wave_y(bx - 8, s->now_ms, y_base, amp, 0u);
    int wr = wave_y(bx + 8, s->now_ms, y_base, amp, 0u);
    int tilt = (wr - wl) / 2;
    if (tilt > 2) tilt = 2;
    if (tilt < -2) tilt = -2;
    int yt = wy - tilt, yb = wy + tilt;
    /* hull: slanted top edge, flat bottom */
    kso_line(c, bx - 9, yt, bx + 9, yb, true);
    kso_line(c, bx - 9, yt, bx - 6, wy + 5, true);
    kso_line(c, bx + 9, yb, bx + 6, wy + 5, true);
    kso_hline(c, bx - 6, wy + 5, 13, true);
    /* mast + triangular sail + flag */
    kso_vline(c, bx, wy - 11, 11, true);
    kso_line(c, bx, wy - 11, bx + 7, wy - 1, true);
    kso_hline(c, bx, wy - 1, 8, true);
    kso_hline(c, bx + 1, wy - 12, 3, true);
}

static void draw_wpm(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

/* Layer name truncated to 10 chars, centered. */
static void draw_layer(kso_canvas_t *c, const kso_state_t *s, int y) {
    char buf[11];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 10; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, y, buf, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int e = energy_of(s);
    int amp = 2 + e / 2;                                /* 2..6 */

    kso_draw_text_centered(c, 32, 2, "OCEAN", true);

    /* sun with rays that pulse through the Bayer matrix (density fade
     * instead of a binary blink) */
    kso_fill_circle(c, 50, 21, 4, true);
    int ray_level = 8 + kso_sin32(s->now_ms / 600u) * 8 / 127;
    for (int a = 0; a < 8; a++) {
        int dx = (kso_sin32((uint32_t)a * 4u) * 7) / 127;
        int dy = (kso_sin32((uint32_t)a * 4u + 8u) * 7) / 127;
        if (bayer_on(50 + dx, 21 + dy, ray_level)) kso_px(c, 50 + dx, 21 + dy, true);
    }

    /* one small cloud drifting across the sky (continuous loop, spec-exempt) */
    int cx = (int)((s->now_ms / 300u) % 90u) - 13;
    kso_hline(c, cx, 15, 7, true);
    kso_hline(c, cx + 2, 13, 3, true);

    /* water surface: two wave lines */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        kso_px(c, x, wave_y(x, s->now_ms, 40, amp, 0u), true);
        kso_px(c, x, wave_y(x, s->now_ms, 44, amp, 11u), true);
    }

    boat(c, s, 30, 40, amp);

    /* underwater: bubbles, a small school, kelp */
    bubbles(c, s, 50, 106, 7, 97u);
    school(c, s, 56, 76, 3, -1, 1234u);
    kelp(c, s, 6, 110, 16, 3u);
    kelp(c, s, 18, 110, 13, 17u);
    kelp(c, s, 56, 110, 15, 29u);

    kso_hline(c, 0, 113, 64, true);
    draw_layer(c, s, 117);
}

/* Submarine with periscope, hull top-left at (x,y), facing dir. */
static void submarine(kso_canvas_t *c, int x, int y, int dir, uint32_t now_ms) {
    kso_round_rect(c, x, y, 22, 8, 4, true);            /* hull */
    kso_rect(c, x + 8, y - 4, 6, 4, true);               /* conning tower */
    kso_vline(c, x + 9, y - 11, 7, true);               /* periscope shaft */
    kso_hline(c, x + 9, y - 11, 4, true);              /* periscope head */
    kso_px(c, x + 12, y - 10, true);
    kso_px(c, x + 4, y + 4, true);                       /* portholes */
    kso_px(c, x + 10, y + 4, true);
    kso_px(c, x + 16, y + 4, true);
    /* two-frame spinning propeller at the rear (100ms frame quantum) */
    int rx = dir > 0 ? x - 1 : x + 22;
    if (((now_ms / 100u) & 1u) == 0u) kso_vline(c, rx, y + 2, 4, true);
    else kso_hline(c, rx - 1, y + 3, 3, true);
}

/* Dashed god rays shining down from the surface. */
static void god_rays(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 3; i++) {
        int x0 = 8 + i * 20 + (kso_sin32(s->now_ms / 900u + (uint32_t)i * 7u) * 2) / 127;
        for (int y = 16; y <= 34; y += 3) {
            kso_px(c, x0 + (y - 16) / 6, y, true);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t tick = (s->now_ms / 100u) % 100000u;      /* quantized */
    int spd = 1 + (int)s->wpm / 20;

    kso_draw_text_centered(c, 32, 2, "DEEP SEA", true);

    /* surface line seen from below + god rays */
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int y = wave_y(x, s->now_ms, 12, 2, 5u);
        kso_px(c, x, y, true);
    }
    god_rays(c, s);

    /* school of fish crossing left to right (eased legs) */
    school(c, s, 32, 48, 5, 1, 777u);

    /* HERO: submarine cruising right to left on eased legs — decelerates
     * into each turn, accelerates out, 1px anticipation counter-move. */
    int travel = (int)KSO_WIDTH + 30;
    uint32_t q = (tick * (uint32_t)spd + 500u) % (uint32_t)(travel * 2);
    bool leg = q < (uint32_t)travel;
    int p = (int)((leg ? q : q - (uint32_t)travel) * 256u / (uint32_t)travel);
    int e = ease_in_out(p);
    int sx, sd;
    if (leg) { sx = travel - travel * e / 256 - 8; sd = -1; }
    else { sx = travel * e / 256 - 8; sd = 1; }
    if (p < 13) sx += leg ? 1 : -1;                   /* anticipation */
    submarine(c, sx, 68, sd, s->now_ms);
    int bt = (int)(tick % 6u);
    ring(c, sx + 11 + (bt & 1), 56 - bt, 1, 16);
    if (bt > 2) ring(c, sx + 12, 50 - bt / 2, 1, 16);

    bubbles(c, s, 80, 110, 6, 4242u);
    kelp(c, s, 10, 112, 14, 5u);
    kelp(c, s, 40, 112, 12, 23u);
    kelp(c, s, 58, 112, 15, 41u);

    kso_hline(c, 0, 116, 64, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    draw_wpm(c, 24, 120, s->wpm);
    /* depth in metres from total keypresses */
    uint32_t total = s->left_presses + s->right_presses;
    int depth = (int)(total % 99u);
    kso_draw_text(c, 44, 120, "D", true);
    char d[4] = {
        (char)('0' + (depth / 10) % 10),
        (char)('0' + depth % 10),
        '\0'
    };
    kso_draw_text(c, 50, 120, d, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
