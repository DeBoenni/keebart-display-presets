// Animation: always
/*
 * PoC 96 — "Warp Starfield" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps while awake: a stateless 3D warp tunnel fully
 * derived from now_ms — identical (state, now_ms) always renders an identical
 * frame, and nothing persists between calls. Each half flies its own 48
 * hashed stars with world extents x0 in -32..32 and y0 in -64..64, sized so
 * the 64x128 viewport holds the tunnel at every depth: z = 1 + (z0 + 64 -
 * now_ms/speed) % 64 sweeps every star from the far plane (z = 64) toward
 * the eye (z = 1) and wraps. Fly speed is 40 + wpm/2 ms per z-step, capped
 * so the motion stays visible at 10 fps: typing throttles the warp, idle
 * cruises. Stars project with pure integer perspective (z >= 1, never a
 * division by zero); near stars (z < 8) draw as fat 2x2 squares.
 *
 * Left:  starfield + "WARP" chip + velocity readout (z-steps/s + gauge).
 * Right: starfield at hash offset 128 + crosshair HUD with WPM digits.
 */
#include "oled_canvas.h"

#define SF_STARS 48u
#define SF_RIGHT_BASE 128u
#define SF_WPM_MAX 120u   /* cap keeps >= 1 z-step per 100 ms frame */

/* Deterministic star hash -> one fixed world-space (x0, y0, z0) per star. */
static uint32_t sf_hash(uint32_t i) {
    uint32_t h = i * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return h;
}

/* Fly speed in ms per z-step; typing (higher wpm) throttles the warp. */
static uint32_t sf_speed_ms(const kso_state_t *s) {
    uint32_t wpm = s->wpm > SF_WPM_MAX ? SF_WPM_MAX : s->wpm;
    return 40u + wpm / 2u;
}

/* 48-star warp tunnel; `base` offsets the hash so each half flies its own sky. */
static void sf_field(kso_canvas_t *c, const kso_state_t *s, uint32_t base) {
    uint32_t step = s->now_ms / sf_speed_ms(s);
    for (uint32_t i = 0; i < SF_STARS; i++) {
        uint32_t h = sf_hash(i + base);
        int x0 = (int)(h % 65u) - 32;          /* -32..32 */
        int y0 = (int)((h >> 8) % 129u) - 64;  /* -64..64 */
        int z0 = (int)((h >> 17) % 64u) + 1;    /* 1..64 */
        /* z: 1..64; unsigned wrap keeps the modulo exact for any now_ms. */
        int z = 1 + (int)(((uint32_t)(z0 + 64) - step) & 63u);
        int sx = 32 + x0 * 32 / z;
        int sy = 64 + y0 * 64 / z;
        if (sx <= -2 || sx >= 64 || sy <= -2 || sy >= 128) continue;
        if (z < 8) kso_fill_rect(c, sx, sy, 2, 2, true);  /* near: fat + fast */
        else kso_px(c, sx, sy, true);
    }
}

/* Left: field + WARP chip + velocity readout. */
static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    sf_field(c, s, 0u);

    /* WARP chip */
    kso_fill_rect(c, 17, 0, 30, 12, false);
    kso_rect(c, 17, 0, 30, 12, true);
    kso_draw_text_centered(c, 32, 3, "WARP", true);

    /* Velocity readout: tunnel flow in z-steps per second (10..25). */
    int vel = (int)(1000u / sf_speed_ms(s));
    char vel_s[3] = {
        (char)('0' + vel / 10 % 10),
        (char)('0' + vel % 10),
        '\0'
    };
    kso_fill_rect(c, 0, 110, 64, 18, false);
    kso_hline(c, 0, 110, 64, true);
    kso_draw_text(c, 8, 114, "VEL", true);
    kso_draw_text(c, 29, 114, vel_s, true);
    kso_draw_text(c, 43, 114, "/S", true);
    kso_rect(c, 1, 124, 62, 4, true);
    kso_fill_rect(c, 3, 125, vel * 57 / 25, 2, true);
}

/* Right: offset field + crosshair HUD + WPM digits. */
static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    sf_field(c, s, SF_RIGHT_BASE);

    /* Crosshair centred on the vanishing point (32, 64). */
    kso_hline(c, 0, 64, 24, true);   /* left arm, x 0..23 */
    kso_hline(c, 40, 64, 24, true);  /* right arm, x 40..63 */
    kso_vline(c, 32, 30, 26, true);  /* top arm, y 30..55 */
    kso_vline(c, 32, 72, 27, true);  /* bottom arm, y 72..98 */
    /* Corner focus brackets framing the tunnel exit. */
    kso_hline(c, 25, 57, 4, true); kso_vline(c, 25, 57, 4, true);
    kso_hline(c, 35, 57, 4, true); kso_vline(c, 38, 57, 4, true);
    kso_hline(c, 25, 70, 4, true); kso_vline(c, 25, 67, 4, true);
    kso_hline(c, 35, 70, 4, true); kso_vline(c, 38, 67, 4, true);

    /* WPM readout panel. */
    kso_fill_rect(c, 5, 106, 54, 20, false);
    kso_rect(c, 5, 106, 54, 20, true);
    kso_draw_text(c, 11, 112, "WPM", true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 35, 112, n, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
