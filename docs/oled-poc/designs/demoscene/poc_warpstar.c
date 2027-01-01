// Animation: always
/*
 * PoC 96 — "Warp Starfield" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps while awake: a stateless 3D warp tunnel fully
 * derived from now_ms — identical (state, now_ms) always renders an identical
 * frame, and nothing persists between calls. Each half flies its own 48
 * hashed stars with world extents x0 in -32..32 and y0 in -64..64, sized so
 * the 64x128 viewport holds the tunnel at every depth: z = 1 + (z0 + 64 -
 * step) % 64 sweeps every star from the far plane (z = 64) toward the eye
 * (z = 1) and wraps. Fly speed is quantized to 100ms frames: idle cruises
 * at one z-step per 100ms, typing throttles the warp to one step per 200ms.
 * Stars project with pure integer perspective (z >= 1, never a division by
 * zero); near stars (z < 8) draw as fat 2x2 squares.
 *
 * Left:  starfield + "WARP" chip + velocity readout (z-steps/s + gauge).
 * Right: starfield at hash offset 128 + crosshair HUD with WPM digits.
 *
 * Motion: hero event — every 5000ms the tunnel surges: a 100ms pull-back
 * (anticipation) then an ease-out burst of +6 z-steps over 400ms
 * (kmo_ease_out), held until the next cycle; cumulative surges keep the
 * wrap seamless. Support: each star drags a Bayer-dithered ghost dot one
 * z-step behind (follow-through). Texture: far stars (z > 48) fade via
 * Bayer dither (level 10) for depth haze. All timings are multiples of
 * 100ms.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define SF_STARS 48u
#define SF_RIGHT_BASE 128u

/* Deterministic star hash -> one fixed world-space (x0, y0, z0) per star. */
static uint32_t sf_hash(uint32_t i) {
    uint32_t h = i * 2654435761u + 0x9E3779B9u;
    h ^= h >> 15;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    return h;
}

/* Fly speed in ms per z-step, quantized to 100ms frames; typing (higher
 * wpm) throttles the warp. */
static uint32_t sf_speed_ms(const kso_state_t *s) {
    return s->wpm > 60u ? 200u : 100u;
}

/* Eased warp surge every 5000ms. Profile sampled at 100ms frames:
 * 0 -> -1 (anticipation pull-back) -> +6 eased (burst) -> hold.
 * Cumulative surges keep the cycle wrap seamless. The return value may
 * wrap negative; callers rely on mod-64 arithmetic (& 63) which stays
 * exact for wrapped values. */
static uint32_t sf_surge(uint32_t now) {
    uint32_t cycle = now % 5000u;
    uint32_t surges = now / 5000u;
    int extra;
    if (cycle < 100u) {
        extra = -(int)(kmo_ease_out(cycle, 100u) / 1000u);
    } else if (cycle < 500u) {
        extra = -1 + (int)(kmo_ease_out(cycle - 100u, 400u) * 7u / 1000u);
    } else {
        extra = 6;
    }
    return (uint32_t)((int)(surges * 6u) + extra);
}

/* 48-star warp tunnel; `base` offsets the hash so each half flies its own sky. */
static void sf_field(kso_canvas_t *c, const kso_state_t *s, uint32_t base) {
    uint32_t step = s->now_ms / sf_speed_ms(s) + sf_surge(s->now_ms);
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
        /* Texture: far stars fade via Bayer dither (depth haze). */
        if (z > 48) {
            kmo_dither_px(c, sx, sy, 10);
            continue;
        }
        /* Follow-through: dithered ghost one z-step behind the hero star. */
        int zt = z + 1;
        kmo_dither_px(c, 32 + x0 * 32 / zt, 64 + y0 * 64 / zt, 6);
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

    /* Velocity readout: tunnel flow in z-steps per second (5 or 10). */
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
    kso_fill_rect(c, 3, 125, vel * 57 / 10, 2, true);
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
