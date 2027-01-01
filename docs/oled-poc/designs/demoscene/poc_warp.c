// Animation: always
/*
 * PoC 7 — "Hyperspace" (OLED 64x128, Sofle Choc Pro).
 *
 * Warp-speed starfield, fully deterministic from now_ms, always-animated at
 * ~10 fps. Warp speed follows typing (wpm): idle = gentle drift, heavy
 * typing = full warp.
 *
 * Left:  star streaks radiating from screen center (classic x/z
 *         projection) plus an occasional shooting star; "WARP" header,
 *         layer-name marquee and WPM readout.
 * Right: the same field (slower) converging on a ringed, shaded planet
 *         with an orbiting moon that passes behind the disc; "ORBIT"
 *         header, "DEEP SPACE" marquee and WPM readout.
 *
 * Motion: field tick quantized to 100ms frames. Hero: the shooting star,
 * one per 5000ms cycle — it charges for 100ms as a dithered pixel at its
 * origin (anticipation), fades in over 200ms (kmo_fade_in_level), then
 * falls on an ease-in curve (kmo_ease_in: accelerating, physical) with a
 * Bayer-dithered trail (kmo_line_d level 10, follow-through). Support:
 * star streaks draw their tails dithered (level 12) with solid heads.
 * Texture: the moon drags a dithered ghost one orbit step behind, and the
 * planet keeps its Bayer-shaded terminator (KMO_BAYER4). All timings are
 * multiples of 100ms; the marquee stays linear per MOTION_SPEC (status).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define WARP_STARS 24
#define WARP_ZMAX 72u

static uint32_t warp_hash(uint32_t i) {
    return i * 2654435761u + 0x9E3779B9u;
}

/* Hyperspace starfield: each star has a fixed direction and impact
   parameter b; its depth z decreases with time, so the projected radius
   b*F/z grows and the star streaks outward from (cx,cy). Tails are
   Bayer-dithered (support layer), heads solid. */
static void warp_field(kso_canvas_t *c, uint32_t now_ms, int wpm,
                       int cx, int cy, int slow) {
    int zspeed = 5 + wpm / 10;                /* depth units per 100 ms tick */
    if (slow > 1) zspeed = 1 + zspeed / slow;
    uint32_t tick = now_ms / 100u;
    uint32_t adv = tick * (uint32_t)zspeed % WARP_ZMAX;
    for (int i = 0; i < WARP_STARS; i++) {
        uint32_t h = warp_hash((uint32_t)i);
        int ux = kso_sin32(h & 31u);
        int uy = kso_sin32((h & 31u) + 8u);
        int b = 5 + (int)((h >> 5) % 16u);     /* impact parameter 5..20 px */
        uint32_t z = ((h >> 9) % WARP_ZMAX + WARP_ZMAX - adv) % WARP_ZMAX;
        if (z < 2u) z = 2u;
        int r_now = b * 48 / (int)z;
        if (r_now > 84) continue;             /* star has left the screen */
        int r_prev = b * 48 / (int)(z + 10u);
        int x1 = cx + ux * r_now / 127;
        int y1 = cy + uy * r_now / 127;
        kmo_line_d(c, cx + ux * r_prev / 127, cy + uy * r_prev / 127, x1, y1, 12);
        if (z < 14u)                           /* near stars get a bright head */
            kso_px(c, x1 + (ux >= 0 ? 1 : -1), y1, true);
    }
}

/* One meteor per 5000 ms cycle, deterministic from the cycle index.
 * Anticipation: 100ms charge pixel at the origin. Enter: 200ms dithered
 * fade-in. Fall: ease-in (accelerating). Trail: dithered (follow-through). */
static void shooting_star(kso_canvas_t *c, uint32_t now_ms) {
    const uint32_t CYCLE = 5000u;
    const uint32_t DUR = 800u;
    uint32_t ph = now_ms % CYCLE;
    if (ph >= DUR) return;
    uint32_t h = warp_hash(now_ms / CYCLE);
    int x0 = 4 + (int)(h % 36u);
    int y0 = 12 + (int)((h >> 8) % 24u);
    if (ph < 100u) {
        kmo_dither_px(c, x0, y0, 8);           /* charge-up (anticipation) */
        return;
    }
    if (ph > DUR - 200u && ((ph / 100u) & 1u) == 1u) return;   /* twinkle out */
    int dx = 100 + (int)(h % 28u);             /* down-right streak */
    int dy = 45 + (int)((h >> 8) % 25u);
    int dist = (int)kmo_ease_in(ph, DUR) * 64 / 1000;  /* 0..64 px, accelerating */
    int d2 = dist > 16 ? dist - 16 : 0;
    int hx = x0 + dx * dist / 127;
    int hy = y0 + dy * dist / 127;
    kmo_line_d(c, x0 + dx * d2 / 127, y0 + dy * d2 / 127, hx, hy, 10);
    int level = kmo_fade_in_level(ph, 200u);   /* soft enter */
    kmo_plot(c, hx, hy, level);
    kmo_plot(c, hx + 1, hy + 1, level);
}

static void draw_moon(kso_canvas_t *c, int mx, int my) {
    kso_fill_circle(c, mx, my, 3, true);
    kso_px(c, mx + 1, my - 1, false);
    kso_px(c, mx + 2, my, false);
}

/* Ringed planet at (cx,cy): squashed ring ellipse (back half hidden by
   the disc), Bayer-shaded terminator lit from upper-left, two dark maria,
   and a moon on a ~3.2 s orbit that disappears behind the planet. The moon
   drags a dithered ghost one orbit step behind (follow-through). */
static void planet_scene(kso_canvas_t *c, uint32_t now_ms, int cx, int cy, int r) {
    for (uint32_t a = 0; a < 32u; a++) {
        int x = cx + kso_sin32(a) * (r + 13) / 127;
        int y = cy + kso_sin32(a + 8u) * (r + 13) / 127 / 3;
        kso_px(c, x, y, true);
    }
    uint32_t m = (now_ms / 100u) & 31u;
    int mx = cx + kso_sin32(m) * (r + 8) / 127;
    int my = cy + kso_sin32(m + 8u) * (r + 8) / 127 / 2;
    bool behind = kso_sin32(m + 8u) > 0;
    /* Follow-through: dithered ghost moon one step behind. */
    uint32_t ml = (m + 31u) & 31u;
    int gx = cx + kso_sin32(ml) * (r + 8) / 127;
    int gy = cy + kso_sin32(ml + 8u) * (r + 8) / 127 / 2;
    kmo_dither_px(c, gx, gy, 6);
    kmo_dither_px(c, gx + 1, gy, 6);
    kmo_dither_px(c, gx, gy + 1, 6);
    if (behind) draw_moon(c, mx, my);
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy > r * r) continue;
            int shade = -(dx + dy) * 90;      /* dot((dx,dy), light dir) */
            int level = shade * 16 / (r * r) + 8;
            if (level < 0) level = 0;
            if (level > 15) level = 15;
            bool on = level > (int)KMO_BAYER4[((cx + dx) & 3) | (((cy + dy) & 3) << 2)];
            if ((dx - 5) * (dx - 5) + (dy + 3) * (dy + 3) <= 9 ||
                (dx + 7) * (dx + 7) + (dy - 6) * (dy - 6) <= 4) on = false;
            kso_px(c, cx + dx, cy + dy, on);
        }
    }
    if (!behind) draw_moon(c, mx, my);
}

static void wpm_line(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, "WPM", true);
    kso_draw_text(c, x + 24, y, n, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    warp_field(c, s->now_ms, (int)s->wpm, 32, 56, 1);
    shooting_star(c, s->now_ms);
    kso_draw_text_centered(c, 32, 2, "WARP", true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 108, lname, s->now_ms, true);
    wpm_line(c, 2, 118, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    warp_field(c, s->now_ms, (int)s->wpm, 32, 60, 4);
    planet_scene(c, s->now_ms, 32, 60, 17);
    kso_draw_text_centered(c, 32, 2, "ORBIT", true);
    kso_draw_marquee_centered(c, 2, 60, 108, "DEEP SPACE * SECTOR 7", s->now_ms, true);
    wpm_line(c, 2, 118, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
