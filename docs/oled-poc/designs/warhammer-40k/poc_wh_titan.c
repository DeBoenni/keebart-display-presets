// Animation: always
/*
 * PoC 54 — "Titan Walker" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: about 10 fps while awake. Every pose is derived from the
 * state snapshot; a 30 s crossing, an 8 s gait, and sine-driven light and
 * reactor pulses need no retained animation state. Recent typing snaps the
 * searchlight forward and boosts reactor output.
 *
 * Motion: ease-out on the searchlight lock blend and reactor surge decay;
 * ease-in on the boost-tail fade; Bayer dither for the tail marker. HERO:
 * the typing boost — the searchlight sweep blends into a fixed forward lock
 * over 200 ms (ease-out) and the reactor surges on an eased 2400 ms decay.
 * Anticipation: the reactor core contracts 1 px on the press frame before
 * expanding. Follow-through: the locked ground marker lingers 100 ms after
 * the boost, Bayer-fading. SUPPORT: weapon-bar boost segments light in a
 * 100 ms stagger (cap 400 ms); alternating gait legs. TEXTURE: starfield,
 * searchlight sweep and crossing walk (continuous loops, linear per spec).
 * Beat durations are multiples of 100 ms.
 *
 * Left:  an original geometric war machine with a boxy torso, shoulder
 *        cannon and alternating reverse-jointed legs crosses a cratered
 *        horizon while its searchlight sweeps the ground.
 * Right: a cockpit panel with a dithered reactor core, weapon status bars,
 *        and WPM presented as REACTOR OUTPUT.
 */
#include "oled_canvas.h"

#define TITAN_CYCLE_MS 30000u
#define TITAN_PHASE_MS 10000u
#define TITAN_INPUT_MS 600u
#define TITAN_GROUND_Y 110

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

/* Recent input is a short, deterministic boost rather than stored state. */
static bool titan_input_active(const kso_state_t *s) {
    uint32_t since = s->now_ms - s->last_press_ms;
    return s->last_press_ms != 0u && since < TITAN_INPUT_MS;
}

/* Reactor level 0..8: WPM supplies the baseline and typing adds a surge.
 * The surge decays on an ease-out curve over 2400 ms. */
static int titan_reactor_level(const kso_state_t *s) {
    uint32_t since = s->now_ms - s->last_press_ms;
    int level = (int)s->wpm / 18;
    if (s->last_press_ms != 0u && since < 2400u) {
        level += 1 + ease_out((int)((2400u - since) * 256u / 2400u)) / 64;
    }
    if (level > 8) level = 8;
    return level;
}

/* Hash-placed stars with a slow sine twinkle. */
static void titan_sky(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 10u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        int x = (int)((h >> 24) % 64u);
        int y = 20 + (int)((h >> 16) % 15u);
        int twinkle = kso_sin32(now_ms / 200u + i * 4u);
        if (twinkle > -100) kso_px(c, x, y, true);
        if (twinkle > 110) {
            kso_px(c, x - 1, y, true);
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y - 1, true);
            kso_px(c, x, y + 1, true);
        }
    }
}

/* Broken ground line and deterministic shallow crater arcs. */
static void titan_ground(kso_canvas_t *c) {
    kso_hline(c, 0, TITAN_GROUND_Y, 64, true);
    for (uint32_t i = 0; i < 7u; i++) {
        uint32_t h = i * 2654435761u + 193u;
        int w = 3 + (int)((h >> 16) % 5u);
        int x = (int)((h >> 24) % 64u) - w / 2;
        int y = 114 + (int)(i % 3u) * 4;
        kso_px(c, x, y - 1, true);
        kso_px(c, x + w - 1, y - 1, true);
        kso_hline(c, x, y, w, true);
        kso_px(c, x + 1, y + 1, true);
        kso_px(c, x + w - 2, y + 1, true);
    }
}

/* A filled cone with ordered dither; typing makes it narrow, solid and fixed. */
static void titan_searchlight(kso_canvas_t *c, int sx, int sy, int target_x,
                              bool boosted, uint32_t now_ms) {
    int spread = boosted ? 4 : 8;
    int dy = TITAN_GROUND_Y - 1 - sy;
    if (dy <= 0) return;

    kso_line(c, sx, sy, target_x - spread, TITAN_GROUND_Y - 1, true);
    kso_line(c, sx, sy, target_x + spread, TITAN_GROUND_Y - 1, true);
    for (int y = sy + 1; y < TITAN_GROUND_Y - 1; y++) {
        int t = y - sy;
        int center = sx + (target_x - sx) * t / dy;
        int half = 1 + (spread - 1) * t / dy;
        for (int x = center - half; x <= center + half; x++) {
            bool dither = (((unsigned)(x + y) + now_ms / 90u) & 1u) == 0u;
            if (boosted || dither) kso_px(c, x, y, true);
        }
    }
    kso_hline(c, target_x - 2, TITAN_GROUND_Y - 2, 5, true);
    if (boosted) {
        kso_hline(c, target_x - 4, TITAN_GROUND_Y - 1, 9, true);
        kso_px(c, target_x, TITAN_GROUND_Y - 4, true);
    }
}

/* Hip -> forward knee -> rear ankle -> forward foot: a reverse-jointed leg. */
static void titan_leg(kso_canvas_t *c, int hip_x, int hip_y,
                      uint32_t phase, bool near_leg) {
    int swing = kso_sin32(phase);
    int lift = (kso_sin32(phase + 8u) + 127) / 128;
    int knee_x = hip_x + 6 + swing / 42;
    int knee_y = hip_y + 14 - lift;
    int ankle_x = knee_x - 10 - swing / 64;
    int ankle_y = 102 - lift * 3;
    int foot_y = TITAN_GROUND_Y - lift * 3;

    kso_line(c, hip_x, hip_y, knee_x, knee_y, true);
    kso_line(c, knee_x, knee_y, ankle_x, ankle_y, true);
    if (near_leg) {
        kso_line(c, hip_x + 1, hip_y, knee_x + 1, knee_y, true);
        kso_line(c, knee_x + 1, knee_y, ankle_x + 1, ankle_y, true);
    }
    kso_fill_circle(c, knee_x, knee_y, near_leg ? 2 : 1, true);
    kso_fill_circle(c, ankle_x, ankle_y, near_leg ? 2 : 1, true);
    kso_line(c, ankle_x, ankle_y, ankle_x + 3, foot_y, true);
    kso_hline(c, ankle_x + 2, foot_y, 9, true);
    kso_vline(c, ankle_x + 10, foot_y - 2, 2, true);
}

/* Original 24x14 geometric torso mask, row-major MSB-first, 3 bytes/row. */
static const uint8_t TITAN_TORSO_MASK[42] = {
    0x07, 0xff, 0xe0, 0x1f, 0xff, 0xf8, 0x3f, 0xff, 0xfc,
    0x7f, 0xff, 0xfe, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0x7f, 0xff, 0xfe, 0x3f, 0xff, 0xfc
};

static void titan_walker(kso_canvas_t *c, int x, int body_y,
                         uint32_t gait, uint32_t now_ms) {
    int hip_y = body_y + 14;
    int tx = x + 7;

    /* Far leg first, then the near leg, gives the slow alternating stride. */
    titan_leg(c, x + 13, hip_y, gait + 16u, false);
    titan_leg(c, x + 25, hip_y, gait, true);

    /* Aerial and rear shoulder sit behind the main torso. */
    kso_line(c, x + 4, body_y - 7, x + 4, body_y + 2, true);
    if (kso_sin32(now_ms / 180u) > 40) kso_px(c, x + 4, body_y - 8, true);
    kso_fill_rect(c, x + 1, body_y + 2, 8, 9, true);

    kso_blit_mask(c, tx, body_y, 24, 14, TITAN_TORSO_MASK, true);

    /* Boxy shoulder armor and an original stepped cannon silhouette. */
    kso_fill_rect(c, x + 28, body_y + 1, 12, 10, true);
    kso_fill_rect(c, x + 33, body_y - 2, 6, 4, true);
    kso_fill_rect(c, x + 31, body_y - 5, 12, 4, true);
    kso_fill_rect(c, x + 42, body_y - 4, 4, 2, true);
    kso_rect(c, x + 2, body_y + 3, 5, 7, false);
    kso_rect(c, x + 31, body_y + 2, 8, 8, false);

    /* Cleared visor and heat vents keep the large silhouette readable. */
    kso_fill_rect(c, tx + 16, body_y + 3, 5, 3, false);
    kso_px(c, tx + 19, body_y + 4, true);
    for (int i = 0; i < 3; i++) {
        kso_vline(c, tx + 4 + i * 3, body_y + 6, 5, false);
    }
    kso_hline(c, tx + 5, body_y + 12, 12, false);
}

/* Concentric armor rings, a pulsing dither glow, and one orbiting scanner. */
static void titan_reactor(kso_canvas_t *c, const kso_state_t *s, int level) {
    const int cx = 32;
    const int cy = 38;
    uint32_t phase = s->now_ms / 110u;
    int wave = kso_sin32(phase);
    /* Anticipation: the core contracts 1 px on the press frame before the
     * surge expands it. */
    uint32_t since = s->now_ms - s->last_press_ms;
    int contract = (s->last_press_ms != 0u && since < 100u) ? 1 : 0;
    int glow_r = 4 + level / 2 + (wave + 127) / 64 - contract;
    int core_r = 2 + level / 3 - contract;
    if (core_r < 1) core_r = 1;

    kso_fill_circle(c, cx, cy, 20, true);
    kso_fill_circle(c, cx, cy, 18, false);
    kso_fill_circle(c, cx, cy, 15, true);
    kso_fill_circle(c, cx, cy, 13, false);

    for (int dy = -13; dy <= 13; dy++) {
        for (int dx = -13; dx <= 13; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 > glow_r * glow_r) continue;
            int x = cx + dx;
            int y = cy + dy;
            bool on = d2 <= core_r * core_r ||
                      (((unsigned)(x + y) + phase) & 1u) == 0u;
            if (level >= 7 && d2 <= (glow_r - 2) * (glow_r - 2)) on = true;
            if (on) kso_px(c, x, y, true);
        }
    }
    kso_fill_circle(c, cx, cy, core_r, true);

    int ox = cx + kso_sin32(phase) * 20 / 127;
    int oy = cy + kso_sin32(phase + 8u) * 20 / 127;
    kso_fill_circle(c, ox, oy, 2, true);
}

static void titan_output_text(kso_canvas_t *c, uint8_t wpm) {
    char text[8] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        ' ', 'W', 'P', 'M', '\0'
    };
    kso_draw_text_centered(c, 32, 82, text, true);
}

/* Four segmented cells per weapon; empty cells remain visible as outlines.
 * Boost segments above `base` light in a 100 ms stagger (cap 400 ms). */
static void titan_weapon_bar(kso_canvas_t *c, int y, const char *label, int level,
                             int base, uint32_t age) {
    if (level > 4) level = 4;
    kso_draw_text(c, 2, y, label, true);
    kso_rect(c, 40, y - 1, 22, 9, true);
    for (int i = 0; i < level; i++) {
        if (i >= base && age < (uint32_t)(i - base) * 100u) continue;
        kso_fill_rect(c, 41 + i * 5, y, 5, 7, true);
    }
    for (int i = 1; i < 4; i++) kso_vline(c, 40 + i * 5, y, 7, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t cycle = (s->now_ms + TITAN_PHASE_MS) % TITAN_CYCLE_MS;
    int x = -46 + (int)(cycle * 110u / TITAN_CYCLE_MS);
    uint32_t gait = s->now_ms / 250u;
    int bob = (kso_sin32(gait * 2u) + 127) / 254;
    int body_y = 43 + bob;
    bool boosted = titan_input_active(s);
    int source_x = x + 30;
    int source_y = body_y + 6;
    int target_x = 32 + kso_sin32(s->now_ms / 140u) * 28 / 127;
    uint32_t boost_age = s->last_press_ms != 0u ? s->now_ms - s->last_press_ms
                                                : 0xFFFFFFFFu;
    int lock_x = source_x + 12;
    if (lock_x > 60) lock_x = 60;
    if (lock_x < 4) lock_x = 4;

    if (boosted) {
        /* Eased lock: the sweep blends into the fixed forward lock over
         * 200 ms (ease-out) instead of snapping. */
        int blend = ease_out((int)(boost_age * 256u / 200u));
        target_x = (target_x * (256 - blend) + lock_x * blend) / 256;
    }

    kso_draw_text_centered(c, 32, 2, "TITAN", true);
    kso_draw_text_centered(c, 32, 11, "WALKER", true);
    titan_sky(c, s->now_ms);
    titan_ground(c);
    titan_searchlight(c, source_x, source_y, target_x, boosted, s->now_ms);
    /* Follow-through: the locked ground marker lingers one frame after the
     * boost ends, Bayer-fading over 100 ms. */
    if (!boosted && boost_age >= TITAN_INPUT_MS &&
        boost_age < TITAN_INPUT_MS + 100u) {
        int opacity = 16 - ease_in((int)((boost_age - TITAN_INPUT_MS) * 256u / 100u)) * 16 / 256;
        if (bayer_lit(lock_x, TITAN_GROUND_Y - 2, opacity)) {
            kso_hline(c, lock_x - 2, TITAN_GROUND_Y - 2, 5, true);
        }
    }
    titan_walker(c, x, body_y, gait, s->now_ms);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    bool boosted = titan_input_active(s);
    int cannon_base = (int)s->wpm / 32 + 1;
    int cannon = cannon_base + (boosted ? 1 : 0);
    int salvo_base = (int)s->wpm / 45;
    int salvo = salvo_base + (boosted ? 2 : 0);
    uint32_t age = s->last_press_ms != 0u ? s->now_ms - s->last_press_ms
                                          : 0xFFFFFFFFu;

    kso_draw_text_centered(c, 32, 2, "TITAN", true);
    kso_hline(c, 2, 11, 60, true);
    titan_reactor(c, s, titan_reactor_level(s));
    kso_draw_text_centered(c, 32, 63, "REACTOR", true);
    kso_draw_text_centered(c, 32, 72, "OUTPUT", true);
    titan_output_text(c, s->wpm);
    titan_weapon_bar(c, 96, "CANNON", cannon, cannon_base, age);
    titan_weapon_bar(c, 108, "SALVO", salvo, salvo_base, age);
    kso_hline(c, 2, 118, 60, true);
    kso_draw_text_centered(c, 32, 121, "COCKPIT", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
