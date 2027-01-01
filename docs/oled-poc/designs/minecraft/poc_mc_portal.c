// Animation: always
/*
 * PoC 956 — "Nether Portal"
 *
 * Always mode: 10 fps while awake. Stateless: every pixel is a pure function
 * of now_ms and the state snapshot, so the swirl and the warp never drift.
 *
 * Left:  an obsidian frame of blocky hash-textured cells surrounds a portal
 *        surface of integer-hash cells that rotate faster near the core and
 *        drift inward, with a hot bright center.
 * Right: the teleport transition: sinusoidal warp streaks shear the whole
 *        half while a pinched light beam flashes at center above a blinking
 *        ENTERING... caption.
 *
 * Motion (kso_motion.h): the beam width pulses on a 2 s eased envelope —
 *        100 ms anticipation dip, ease-out-back pop, ease-in-out settle —
 *        instead of linear steps; the warp streaks surge one frame behind
 *        the flare (follow-through); the ENTERING... dots pop in one per
 *        100 ms frame and hold (stagger) instead of cycling linearly, and
 *        the caption fades through the 4x4 Bayer matrix at the cycle edges.
 *        The portal surface cells render as Bayer dither density driven by
 *        the hash value (kmo_dither_px) instead of a binary threshold, so
 *        the vortex reads as a soft swirling fade.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t mp_hash(uint32_t a, uint32_t b) {
    uint32_t h = (a * 2654435761u) ^ (b * 40503u) ^ 0x9e3779b9u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h >> 24; /* eight bits: 0..255 */
}

static int mp_isqrt(int v) {
    int r = 0;
    while ((r + 1) * (r + 1) <= v) r++;
    return r;
}

/* Blocky obsidian frame around the portal opening x 12..51, y 26..105. */
static void mp_frame(kso_canvas_t *c) {
    for (int y = 22; y <= 109; y++) {
        for (int x = 8; x <= 55; x++) {
            bool opening = (x >= 12 && x <= 51 && y >= 26 && y <= 105);
            if (opening) continue;
            uint32_t h = mp_hash((uint32_t)(x >> 2), (uint32_t)(y >> 2));
            kso_px(c, x, y, h > 28u);
        }
    }
}

/* Swirling portal surface: hash cells rotated by a radius-dependent angle. */
static void mp_portal(kso_canvas_t *c, uint32_t now) {
    for (int y = 26; y <= 105; y++) {
        for (int x = 12; x <= 51; x++) {
            int dx = x - 31;
            int dy = y - 65;
            int r = mp_isqrt(dx * dx + dy * dy);
            if (r > 27) continue; /* dark rim inside the opening */
            /* vortex: angular speed falls off with radius (phase 0..31) */
            uint32_t rot = ((now / 60u) * (28u / (uint32_t)(r + 2u))) & 31u;
            int cs = kso_sin32(rot + 8u);
            int sn = kso_sin32(rot);
            int rx = (dx * cs - dy * sn) / 127;
            int ry = (dx * sn + dy * cs) / 127;
            /* radial drift term scrolls the hash field toward the core */
            uint32_t h = mp_hash((uint32_t)(rx / 2 + 128u) * 256u + (uint32_t)(ry / 2 + 128u),
                                 (uint32_t)r + now / 130u);
            /* hash value drives Bayer dither density (0..15) instead of a
               binary on/off threshold — a soft swirling fade */
            int lvl = (int)(h & 15u);
            if (r <= 2) lvl = 16; /* hot core */
            kmo_dither_px(c, x, y, lvl);
        }
    }
}

static void mp_render_left(kso_canvas_t *c, const kso_state_t *s) {
    mp_frame(c);
    mp_portal(c, s->now_ms);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "PORTAL", true);
}

/* Flare envelope on a 2000 ms cycle: 100 ms anticipation dip, a playful
 * ease-out-back pop, then a long ease-in-out settle. Per-mille output
 * (negative during the dip, ~1100 at the overshoot peak). */
static int mp_flare(uint32_t now) {
    uint32_t p = now % 2000u;
    if (p < 100u) return -250;                              /* anticipation */
    if (p < 500u) return kmo_ease_out_back(p - 100u, 400u); /* pop */
    return 1000 - kmo_ease_in_out(p - 500u, 1500u);         /* settle */
}

/* Horizontal warp streaks sheared sideways by a row-dependent sine. The
 * shear amplitude surges one frame behind the beam flare (follow-through). */
static void mp_warp_streaks(kso_canvas_t *c, uint32_t now) {
    uint32_t lag = now >= 100u ? now - 100u : 0u;
    int amp = 8 + mp_flare(lag) * 8 / 1000;
    for (int y = 0; y < 110; y += 2) {
        int off = kso_sin32((uint32_t)y * 2u + now / 45u) * amp / 127;
        for (int x = 0; x < 64; x++) {
            int m = (x + off) & 7;
            if (m < 2) kso_px(c, x, y, true);
            if (m == 5) kso_px(c, x, y + 1, true);
        }
    }
}

/* Pinched vertical light beam at center, widening as it leaves the middle.
 * Width rides the eased flare envelope instead of linear steps. */
static void mp_beam(kso_canvas_t *c, uint32_t now) {
    int w = 3 + mp_flare(now) * 7 / 1000;
    if (w < 1) w = 1;
    int cx = 32 + kso_sin32(now / 300u) * 3 / 127;
    for (int y = 14; y < 110; y++) {
        if ((y & 3) == 3) continue;
        kso_hline(c, cx - w / 2, y, w, true);
    }
}

/* Text drawn through the Bayer matrix so it can fade (1-bit "opacity"). */
static void mp_dither_text_centered(kso_canvas_t *c, int cx, int y, const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) kmo_dither_px(c, x + col, y + row, level);
            }
        }
    }
}

/* Blinking ENTERING... caption: dots pop in one per 100 ms frame (stagger),
 * hold, then fade out through the Bayer matrix at the cycle edges (was a
 * hard blink off). Phase-offset from the beam flare so the two never pulse
 * in lockstep. */
static void mp_enter_text(kso_canvas_t *c, uint32_t now) {
    uint32_t cyc = (now + 700u) % 2000u;
    if (cyc >= 1400u) return; /* off for the rest of the cycle */
    int lvl = 16;
    if (cyc < 200u) lvl = kmo_fade_in_level(cyc, 200u);
    else if (cyc > 1200u) lvl = kmo_fade_out_level(cyc - 1200u, 200u);
    char buf[12];
    memcpy(buf, "ENTERING", 8);
    int i = 8;
    int dots = (int)(cyc / 100u);
    if (dots > 3) dots = 3;
    for (int d = 0; d < dots && i < 11; d++) buf[i++] = '.';
    buf[i] = '\0';
    kso_fill_rect(c, 0, 114, 64, 14, false);
    mp_dither_text_centered(c, 32, 117, buf, lvl);
}

static void mp_render_right(kso_canvas_t *c, const kso_state_t *s) {
    mp_warp_streaks(c, s->now_ms);
    mp_beam(c, s->now_ms);
    mp_enter_text(c, s->now_ms);
    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_hline(c, 0, 12, 64, true);
    kso_draw_text_centered(c, 32, 3, "WARP", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) mp_render_left(c, s);
    else mp_render_right(c, s);
}
