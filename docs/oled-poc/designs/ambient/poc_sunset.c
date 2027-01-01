// Animation: balanced
/*
 * PoC 210 — "Sunset & Power Lines" (OLED 64x128, Sofle Choc Pro).
 *
 * Anime silhouette scene: a banded sun sinking behind the ground line, a
 * telephone pole with catenary wires (integer parabolas) and two-frame
 * birds drifting across the sky. wpm acts as the wind: birds fly faster
 * while you type.
 *
 * Left:  banded sun sinking over the ground, pole silhouette on the
 *        right with 3 sagging wires, 2 drifting birds, layer name.
 * Right: sun cropped at the right screen edge, diagonal wires from a pole
 *        at the left, WPM readout sitting on the ground line, faster birds.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms.
 *   Easing: the sun's sink/rise is a sine (naturally eased) instead of the
 *     old triangle wave — no robotic linear reversal at the extremes.
 *   HERO    — a sunset flare every 6000 ms: 100 ms anticipation (a dark
 *             band cuts the disc), then two glow rings expand on 700 ms
 *             ease-out curves, staggered 100 ms apart (follow-through),
 *             fading through Bayer dither.
 *   SUPPORT — birds drift on frame-quantized wind (1..3 frames per px from
 *             wpm) with staggered flaps and a sine bob; the wires stay
 *             still anchors (integer parabolas already).
 *   TEXTURE — stars fade in through Bayer dither as the sun sinks lower
 *             (density tied to sun height); the banded disc keeps its
 *             hard bands as the graphic anchor.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

#define SUN_R 14
#define GROUND_Y 100
#define SS_CYCLE 6000u

/* Sun centre height: 40 s sine cycle (400 frames), 58..98 — sinusoidal
 * sink and rise, naturally eased at both extremes (was a triangle wave).
 * Phase advances in whole 100 ms frames. */
static int sun_cy(uint32_t now_ms) {
    uint32_t ph = ((now_ms / 100u) % 400u) * 32u / 400u;
    return 78 - (kso_sin32(ph) * 20) / 127;
}

/* Sunset flare envelope; e = ms into the 6000 ms cycle.
 * [0,100) anticipation -1 (dark band), [100,800) ring life, else rest. */
static int flare_active(uint32_t e) {
    return e < 800u;
}

/* Banded sun: filled circle with a horizontal gap every 4th row,
 * clipped at the ground line. During the anticipation frame a dark band
 * cuts the disc (the sun "inhales" before the flare). */
static void banded_sun(kso_canvas_t *c, int cx, int cy, int r, int anticip) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int y = cy + dy;
            if (dx * dx + dy * dy > r * r) continue;
            if (y >= GROUND_Y) continue;
            if (((unsigned)y % 4u) == 3u) continue;
            if (anticip && dy >= -1 && dy <= 1) continue;   /* dark band */
            kso_px(c, cx + dx, y, true);
        }
    }
}

/* HERO flare: two dithered glow rings expand on ease-out curves above the
 * ground, the second 100 ms behind the first, fading as they travel. */
static void sun_flare(kso_canvas_t *c, uint32_t now, int cx, int cy, int r) {
    uint32_t cyc = now % SS_CYCLE;
    for (int k = 0; k < 2; k++) {
        uint32_t e = (cyc + SS_CYCLE - 100u - (uint32_t)k * 100u) % SS_CYCLE;
        if (!flare_active(e)) continue;
        int t = ease_out((int)(e * 256u / 700u));
        int rr = r + 2 + (10 * t) / 256;
        int level = 16 - ease_in_out((int)(e * 256u / 700u)) * 16 / 256;
        for (uint32_t a = 0u; a < 32u; a += 2u) {
            int hx = cx + kso_sin32(a) * rr / 127;
            int hy = cy + kso_sin32(a + 8u) * rr / 127;
            if (hy < GROUND_Y) px_dither(c, hx, hy, level);
        }
    }
}

/* Stars that fade in through Bayer dither as the sun sinks (TEXTURE):
 * density is tied to the sun's height, so the sky darkens organically. */
static void evening_stars(kso_canvas_t *c, uint32_t now, int cy) {
    int level = (cy - 58) * 16 / 40;                  /* 0..16 with depth */
    if (level <= 0) return;
    for (int i = 0; i < 10; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 77u;
        int x = 2 + (int)((h >> 16) % 60u);
        int y = 4 + (int)((h >> 8) % 40u);
        int tw = level - 4 + kso_sin32(now / 300u + (uint32_t)i * 5u) * 4 / 127;
        if (tw < 0) tw = 0;
        px_dither(c, x, y, tw);
    }
}

/* Two-frame bird at (bx, by): wings up / wings down. */
static void bird(kso_canvas_t *c, int bx, int by, bool wings_up) {
    if (wings_up) {
        kso_px(c, bx - 3, by + 1, true);
        kso_px(c, bx - 2, by,     true);
        kso_px(c, bx - 1, by - 1, true);
        kso_px(c, bx,     by,     true);
        kso_px(c, bx + 1, by - 1, true);
        kso_px(c, bx + 2, by,     true);
        kso_px(c, bx + 3, by + 1, true);
    } else {
        kso_px(c, bx - 3, by - 1, true);
        kso_px(c, bx - 2, by,     true);
        kso_px(c, bx - 1, by + 1, true);
        kso_px(c, bx,     by,     true);
        kso_px(c, bx + 1, by + 1, true);
        kso_px(c, bx + 2, by,     true);
        kso_px(c, bx + 3, by - 1, true);
    }
}

/* Wind from wpm, quantized to whole 100 ms frames per pixel: 3 frames/px
 * at rest, 2 at moderate typing, 1 when typing fast. */
static uint32_t wind_frames(uint8_t wpm) {
    if (wpm >= 60u) return 1u;
    if (wpm >= 30u) return 2u;
    return 3u;
}

/* Integer-parabola catenary wire from (px, y0) sagging to both edges. */
static void wire(kso_canvas_t *c, int px, int y0, int sag) {
    if (px < 8) px = 8;
    if (px > 55) px = 55;
    int l2 = px * px;
    int rspan = 63 - px;
    int r2 = rspan * rspan;
    for (int x = 0; x <= 63; x++) {
        int dx = (x < px) ? (px - x) : (x - px);
        int span2 = (x < px) ? l2 : r2;
        int y = y0 + (sag * dx * dx) / span2;
        kso_px(c, x, y, true);
    }
}

/* Telephone pole silhouette from top to bot. */
static void pole(kso_canvas_t *c, int px, int top, int bot) {
    kso_vline(c, px, top, bot - top + 1, true);
    kso_vline(c, px + 1, top + 6, bot - top - 5, true);
    kso_hline(c, px - 8, top + 4, 17, true);   /* crossarm */
    kso_px(c, px - 6, top + 3, true);           /* insulators */
    kso_px(c, px + 6, top + 3, true);
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

static void ground(kso_canvas_t *c) {
    kso_hline(c, 0, GROUND_Y, 64, true);
    kso_hline(c, 0, GROUND_Y + 2, 64, true);
    for (int x = 4; x < 64; x += 9) {
        kso_px(c, x, GROUND_Y - 1, true);
        kso_px(c, x + 1, GROUND_Y - 2, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int cy = sun_cy(now);
    uint32_t wind = wind_frames(s->wpm);
    uint32_t cyc = now % SS_CYCLE;

    kso_draw_text_centered(c, 32, 2, "SUNSET", true);
    evening_stars(c, now, cy);
    banded_sun(c, 24, cy, SUN_R, cyc < 100u);
    sun_flare(c, now, 24, cy, SUN_R);

    pole(c, 46, 34, GROUND_Y);
    wire(c, 46, 40, 12);
    wire(c, 46, 45, 15);
    wire(c, 46, 50, 18);

    /* birds: quantized wind drift, staggered flaps, sine bob */
    bool up = ((now / 300u) & 1u) == 0u;
    int b1 = (int)((now / 100u / wind) % 84u) - 10;
    int b2 = (int)((now / 100u / wind + 40u) % 84u) - 10;
    int bob1 = kso_sin32(now / 300u) * 2 / 127;
    int bob2 = kso_sin32(now / 300u + 11u) * 2 / 127;
    bird(c, b1, 24 + bob1, up);
    bird(c, b2, 38 + bob2, !up);

    ground(c);

    char buf[11];
    const char *n = s->layer_name[0] ? s->layer_name : "BASE";
    int i = 0;
    for (; n[i] && i < 10; i++) buf[i] = n[i];
    buf[i] = '\0';
    kso_draw_text_centered(c, 32, 110, buf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    int cy = sun_cy(now);
    uint32_t wind = wind_frames(s->wpm);
    uint32_t cyc = now % SS_CYCLE;

    evening_stars(c, now, cy);
    banded_sun(c, 72, cy, 16, cyc < 100u);          /* cropped at the right edge */
    sun_flare(c, now, 72, cy, 16);

    /* diagonal wires off the pole at the left */
    pole(c, 10, 44, GROUND_Y);
    kso_line(c, 10, 48, 66, 70, true);
    kso_line(c, 10, 52, 66, 80, true);
    kso_line(c, 10, 56, 66, 90, true);

    /* birds; wind = wpm, staggered flaps, sine bob */
    bool up = ((now / 200u) & 1u) == 0u;
    int b = (int)((now / 100u / wind) % 80u) - 8;
    int bob = kso_sin32(now / 300u + 5u) * 2 / 127;
    bird(c, b, 24 + bob, up);
    bird(c, 60 - b, 36 - bob, !up);

    /* ground line with the WPM readout sitting on it */
    kso_hline(c, 0, GROUND_Y, 64, true);
    kso_draw_text(c, 2, GROUND_Y - 8, "WPM", true);
    draw_wpm3(c, 26, GROUND_Y - 8, s->wpm);
    for (int x = 3; x < 64; x += 8) kso_px(c, x, GROUND_Y + 2, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
