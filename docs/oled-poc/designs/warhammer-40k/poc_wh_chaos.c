// Animation: always
/*
 * PoC 50 — "Chaos Vortex" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a warp maelstrom driven entirely by now_ms, with modifier
 * keys adding spin, jitter, and unstable whispers. All artwork is original
 * procedural geometry; no franchise sprites, logos, or character designs.
 *
 * Motion: a deliberate 4 s hero beat on top of the continuous loops. HERO:
 * the warp surge — every 4000 ms an ease-out shock ring expands from the
 * core, revealed in four 100 ms arc segments (stagger cap 400 ms) while
 * Bayer-fading as it travels; a 100 ms afterglow follows it (follow-
 * through). Anticipation: the star core contracts 1-2 px during the frame
 * before each surge. SUPPORT: starburst pulse and tentacle waves.
 * TEXTURE: counter-rotating rings and dust (continuous loops, linear per
 * spec). Surge beats are multiples of 100 ms; ambient oscillator rates are
 * continuous-loop exemptions.
 *
 * Left:  five checkerboard-dither rings counter-rotate around a dark eye;
 *        a slow sine breathes the eight-point star while curved tentacles
 *        reach through the outer rings.
 * Right: a large solid starburst and eight waving ray-tentacles dominate
 *        the field, with a THE WARP marquee and glitching whisper fragments.
 */
#include "oled_canvas.h"

#define WH_RING_COUNT 5
#define WH_SURGE_CYCLE_MS 4000u
#define WH_SURGE_MS       800u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * Surge beat durations are multiples of 100 ms (one frame at 10 fps);
 * ambient oscillator rates stay continuous-loop exemptions.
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

/* Annulus limits are squared radii, avoiding a square root per pixel. */
static const uint16_t WH_RING_LO[WH_RING_COUNT] = {
    121u, 484u, 1089u, 1936u, 3136u
};
static const uint16_t WH_RING_HI[WH_RING_COUNT] = {
    256u, 729u, 1444u, 2500u, 4096u
};
static const uint8_t WH_RING_MID[WH_RING_COUNT] = { 13u, 24u, 35u, 47u, 60u };
static const uint32_t WH_RING_RATE[WH_RING_COUNT] = { 90u, 71u, 57u, 43u, 34u };

/* Original 8x8 geometric warp-spark, row-major and MSB-first. */
static const uint8_t WH_CORE_MASK[8] = {
    0x18u, 0x3cu, 0x7eu, 0xffu, 0xffu, 0x7eu, 0x3cu, 0x18u
};
static const char WH_GLYPHS[] = "!<>?/\\[]#*+=:";

static uint32_t wh_hash(uint32_t i) {
    return i * 2654435761u + 97u;
}

static int wh_abs(int v) {
    return v < 0 ? -v : v;
}

/* Approximate a clockwise angle in 64 steps: right=0, down=16, left=32. */
static uint32_t wh_angle(int dx, int dy) {
    int ax = wh_abs(dx);
    int ay = wh_abs(dy);
    int a;

    if (ax == 0 && ay == 0) return 0u;
    if (ax >= ay) {
        if (dx >= 0) {
            if (dy >= 0) a = (ay * 8) / ax;
            else a = 64 - (ay * 8) / ax;
        } else {
            if (dy >= 0) a = 32 - (ay * 8) / ax;
            else a = 32 + (ay * 8) / ax;
        }
    } else {
        if (dy >= 0) {
            if (dx >= 0) a = 16 - (ax * 8) / ay;
            else a = 16 + (ax * 8) / ay;
        } else {
            if (dx >= 0) a = 48 + (ax * 8) / ay;
            else a = 48 - (ax * 8) / ay;
        }
    }
    return (uint32_t)a & 63u;
}

static int wh_mod_level(uint8_t mods) {
    int level = 0;
    if ((mods & KSO_MOD_CTRL) != 0u) level++;
    if ((mods & KSO_MOD_SHIFT) != 0u) level++;
    if ((mods & KSO_MOD_ALT) != 0u) level++;
    if ((mods & KSO_MOD_GUI) != 0u) level++;
    return level;
}

/* Modifiers displace the whole maelstrom, rather than changing its layout. */
static int wh_jitter(uint32_t now_ms, int boost, uint32_t salt) {
    if (boost <= 0) return 0;
    return (kso_sin32(now_ms / 47u + salt) * boost) / 127;
}

/* Continuous rotation uses a phase; oscillation elsewhere uses sin32. */
static uint32_t wh_spin(uint32_t now_ms, uint32_t rate, int boost, bool reverse) {
    if (boost > 0) {
        rate /= (uint32_t)(boost + 1);
        if (rate < 8u) rate = 8u;
    }
    uint32_t phase = now_ms / rate;
    return reverse ? 0u - phase : phase;
}

static int wh_ring_index(int r2) {
    for (int i = 0; i < WH_RING_COUNT; i++) {
        if (r2 >= (int)WH_RING_LO[i] && r2 <= (int)WH_RING_HI[i]) return i;
    }
    return -1;
}

/* Polar checkerboards: each annulus has its own speed and direction. */
static void wh_rings(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                     int boost, int rings, int top, int bottom, bool sparse) {
    if (rings > WH_RING_COUNT) rings = WH_RING_COUNT;
    if (top < 0) top = 0;
    if (bottom >= (int)KSO_HEIGHT) bottom = (int)KSO_HEIGHT - 1;

    for (int y = top; y <= bottom; y++) {
        int dy = y - cy;
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int dx = x - cx;
            int r2 = dx * dx + dy * dy;
            int ring = wh_ring_index(r2);
            if (ring < 0 || ring >= rings) continue;

            uint32_t spin = wh_spin(now_ms, WH_RING_RATE[ring], boost,
                                    (ring & 1) != 0);
            uint32_t slot = (wh_angle(dx, dy) + spin + (uint32_t)ring * 11u) & 63u;
            uint32_t radial = (uint32_t)r2 / (28u + (uint32_t)ring * 9u);
            uint32_t cell = (slot >> 1) + radial + (uint32_t)ring;
            bool on = (cell & 1u) == 0u;

            /* Fine checker grain keeps the broad polar cells dithered. */
            if (ring != 2) on = on && (((x + y) & 1) == 0);
            if (ring == 4) on = on && ((slot & 3u) != 0u);
            if (sparse) {
                on = on && (((x + y + (int)(spin & 3u)) & 3) == 0);
            }
            if (on) kso_px(c, x, y, true);
        }
    }
}

/* Broken circular crests make the counter-rotation readable at 64 pixels. */
static void wh_ring_edges(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                          int boost, int rings, bool sparse) {
    if (rings > WH_RING_COUNT) rings = WH_RING_COUNT;
    for (int ring = 0; ring < rings; ring++) {
        uint32_t spin = wh_spin(now_ms, WH_RING_RATE[ring], boost,
                                (ring & 1) != 0);
        int radius = WH_RING_MID[ring];
        for (uint32_t a = 0; a < 32u; a++) {
            uint32_t marked = a + spin + (uint32_t)ring;
            if ((marked & 1u) != 0u) continue;
            if (sparse && ((marked & 3u) != 0u)) continue;
            uint32_t b = a + 1u;
            int x0 = cx + kso_sin32(a + 8u) * radius / 127;
            int y0 = cy + kso_sin32(a) * radius / 127;
            int x1 = cx + kso_sin32(b + 8u) * radius / 127;
            int y1 = cy + kso_sin32(b) * radius / 127;
            kso_line(c, x0, y0, x1, y1, true);
        }
    }
}

/* Hash-placed warp dust; sin32 controls twinkle, not placement. */
static void wh_dust(kso_canvas_t *c, uint32_t now_ms, int boost,
                    int top, int bottom, uint32_t seed) {
    int span = bottom - top;
    if (span <= 0) return;
    for (uint32_t i = 0; i < 18u; i++) {
        uint32_t h = wh_hash(i + seed);
        int x = (int)((h >> 24) & 63u);
        int y = top + (int)((h >> 16) % (uint32_t)span);
        int twinkle = kso_sin32(now_ms / (boost > 0 ? 55u : 140u) + i * 3u + seed);
        if (twinkle > -110) {
            kso_px(c, x, y, true);
            if (twinkle > 115) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* A tapered triangular ray, optionally striped instead of solid. */
static void wh_star_ray(kso_canvas_t *c, int cx, int cy, uint32_t phase,
                        int inner, int outer, int width, bool solid) {
    int span = outer - inner;
    if (span <= 0) return;
    int dx = kso_sin32(phase + 8u);
    int dy = kso_sin32(phase);

    for (int r = inner; r <= outer; r++) {
        int half = width * (outer - r) / span;
        int px = cx + dx * r / 127;
        int py = cy + dy * r / 127;
        int ox = (-dy) * half / 127;
        int oy = dx * half / 127;
        if (solid || ((r + (int)(phase & 3u)) & 1) == 0) {
            kso_line(c, px - ox, py - oy, px + ox, py + oy, true);
        }
    }
    kso_px(c, cx + dx * outer / 127, cy + dy * outer / 127, true);
}

/* Dark eye, bright rim, original mask pupil, and an orbiting glint. */
static void wh_core(kso_canvas_t *c, int cx, int cy, int eye_r,
                    uint32_t now_ms, int boost) {
    kso_fill_circle(c, cx, cy, eye_r + 2, true);
    kso_fill_circle(c, cx, cy, eye_r, false);
    kso_blit_mask(c, cx - 4, cy - 4, 8, 8, WH_CORE_MASK, true);
    kso_fill_rect(c, cx - 1, cy - 3, 2, 6, false);
    kso_px(c, cx - 3, cy - 3, true);

    uint32_t phase = now_ms / (boost > 0 ? 60u : 120u);
    int gx = cx + kso_sin32(phase + 8u) * (eye_r + 3) / 127;
    int gy = cy + kso_sin32(phase) * (eye_r + 3) / 127;
    kso_px(c, gx, gy, true);
}

/* Eight original geometric points; the right half uses the larger solid form.
 * contract is the 1-frame anticipation squeeze before each warp surge. */
static void wh_starburst(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                         int boost, bool large, int contract) {
    int base = large ? 30 : 22;
    int amplitude = large ? 4 : 5;
    int inner = large ? 10 : 7;
    int width = large ? 5 : 3;
    int eye_r = large ? 8 : 6;
    uint32_t pulse_rate = boost > 0 ? 90u : (large ? 150u : 180u);
    int pulse = kso_sin32(now_ms / pulse_rate + (large ? 3u : 0u));
    int radius = base + pulse * amplitude / 127 - contract * 2;
    uint32_t rotation = (now_ms / (boost > 0 ? 80u : 240u)) & 3u;

    for (int i = 0; i < 8; i++) {
        int wave = kso_sin32(now_ms / (boost > 0 ? 55u : 110u) + (uint32_t)i * 5u);
        int length = radius + ((i & 1) ? -2 : 2) + wave * (1 + boost) / 127;
        wh_star_ray(c, cx, cy, (uint32_t)i * 4u + rotation,
                    inner, length, width, large);
    }
    wh_core(c, cx, cy, eye_r - contract, now_ms, boost);
}

/* Eight segmented, sine-bent tentacles with optional geometric barbs. */
static void wh_tentacles(kso_canvas_t *c, int cx, int cy, uint32_t now_ms,
                         int boost, int inner, int outer, bool barbs) {
    uint32_t rotation = (now_ms / (boost > 0 ? 70u : 220u)) & 3u;
    for (int i = 0; i < 8; i++) {
        uint32_t base = (uint32_t)i * 4u + rotation;
        int previous_x = cx;
        int previous_y = cy;
        for (int j = 0; j <= 6; j++) {
            int radius = inner + (outer - inner) * j / 6;
            int wave = kso_sin32(now_ms / (boost > 0 ? 45u : 90u) +
                                 (uint32_t)i * 5u + (uint32_t)j * 3u);
            int bend = wave * (j + 2 + boost) / 127;
            if (bend > 10) bend = 10;
            if (bend < -10) bend = -10;
            uint32_t a = (uint32_t)((int)base + bend);
            int vx = kso_sin32(a + 8u);
            int vy = kso_sin32(a);
            int x = cx + vx * radius / 127;
            int y = cy + vy * radius / 127;

            if (j > 0) kso_line(c, previous_x, previous_y, x, y, true);
            if (barbs && j >= 2 && (j & 1) == 0) {
                int side = (j & 2) ? 1 : -1;
                int bx = x + (-vy) * side * 3 / 127;
                int by = y + vx * side * 3 / 127;
                kso_line(c, x, y, bx, by, true);
            }
            if ((j & 1) == 0) kso_px(c, x, y, true);
            previous_x = x;
            previous_y = y;
        }
    }
}

/* Deterministic glyph corruption and dropouts for the warp whispers. */
static void wh_glitch_text(kso_canvas_t *c, int cx, int y, const char *text,
                           uint32_t now_ms, int boost, uint32_t seed) {
    uint32_t tick = now_ms / (boost > 0 ? 55u : 130u);
    int width = kso_text_width(text);
    int x = cx - width / 2 + wh_jitter(now_ms, boost, seed);
    uint32_t chance = boost > 0 ? 3u : 7u;

    for (int i = 0; text[i] != '\0'; i++) {
        uint32_t h = wh_hash((uint32_t)i * 19u + tick * 23u + seed);
        char ch = text[i];
        if (((h >> 24) % chance) == 0u) {
            ch = WH_GLYPHS[(h >> 16) % (uint32_t)(sizeof(WH_GLYPHS) - 1u)];
        }
        if (((h >> 28) & 7u) != 0u || boost > 0) {
            kso_draw_char(c, x + i * 6, y, ch, true);
        }
    }
    if (y + 8 < (int)KSO_HEIGHT && ((wh_hash(tick + seed) >> 24) % 5u) == 0u) {
        kso_hline(c, cx - width / 2, y + 8, width + 2, true);
    }
}

/* HERO beat: every 4 s the maelstrom exhales. An ease-out shock ring
 * expands from the core, revealed in four 100 ms arc segments (stagger
 * radiating around the focal point, 400 ms cap) while Bayer-fading as it
 * travels; a 100 ms afterglow settles one frame later (follow-through). */
static void wh_surge(kso_canvas_t *c, int cx, int cy, uint32_t cycle) {
    if (cycle >= WH_SURGE_MS + 100u) return;
    int radius;
    int opacity;
    if (cycle < WH_SURGE_MS) {
        radius = 6 + ease_out((int)(cycle * 256u / WH_SURGE_MS)) * 26 / 256;
        opacity = 16 - ease_in((int)(cycle * 256u / WH_SURGE_MS)) * 16 / 256;
    } else {
        radius = 32;
        opacity = 8 - ease_in((int)((cycle - WH_SURGE_MS) * 256u / 100u)) * 8 / 256;
    }
    for (uint32_t a = 0; a < 32u; a++) {
        uint32_t seg_delay = (a / 8u) * 100u;
        int x;
        int y;
        if (cycle < seg_delay) continue;  /* staggered arc reveal */
        x = cx + kso_sin32(a + 8u) * radius / 127;
        y = cy + kso_sin32(a) * radius / 127;
        if (bayer_lit(x, y, opacity)) kso_px(c, x, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int boost = wh_mod_level(s->mods);
    int cx = 32 + wh_jitter(s->now_ms, boost, 3u);
    int cy = 64 + wh_jitter(s->now_ms, boost, 19u);
    uint32_t cycle = s->now_ms % WH_SURGE_CYCLE_MS;
    /* Anticipation: the core contracts for one frame before each surge. */
    int contract = cycle >= WH_SURGE_CYCLE_MS - 100u ? 1 : 0;

    wh_dust(c, s->now_ms, boost, 0, 128, 17u);
    wh_rings(c, cx, cy, s->now_ms, boost, WH_RING_COUNT, 0, 127, false);
    wh_ring_edges(c, cx, cy, s->now_ms, boost, WH_RING_COUNT, false);
    wh_tentacles(c, cx, cy, s->now_ms, boost, 40, 76, false);
    wh_starburst(c, cx, cy, s->now_ms, boost, false, contract);
    wh_surge(c, cx, cy, cycle);

    /* A small cleared caption lane keeps the full-screen field readable. */
    kso_fill_rect(c, 0, 114, 64, 14, false);
    kso_hline(c, 0, 114, 64, true);
    kso_draw_text_centered(c, 32, 118, "VORTEX", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int boost = wh_mod_level(s->mods);
    int cx = 32 + wh_jitter(s->now_ms, boost, 5u);
    int cy = 54 + wh_jitter(s->now_ms, boost, 23u);
    uint32_t cycle = s->now_ms % WH_SURGE_CYCLE_MS;
    int contract = cycle >= WH_SURGE_CYCLE_MS - 100u ? 1 : 0;

    wh_dust(c, s->now_ms, boost, 10, 100, 71u);
    wh_rings(c, cx, cy, s->now_ms, boost, 4, 10, 99, true);
    wh_ring_edges(c, cx, cy, s->now_ms, boost, 4, true);
    wh_tentacles(c, cx, cy, s->now_ms, boost, 30, 49, true);
    wh_starburst(c, cx, cy, s->now_ms, boost, true, contract);
    wh_surge(c, cx, cy, cycle);

    kso_fill_rect(c, 0, 0, 64, 10, false);
    kso_draw_text_centered(c, 32, 2, "CHAOS", true);
    kso_fill_rect(c, 0, 101, 64, 27, false);
    kso_hline(c, 0, 101, 64, true);
    kso_draw_marquee_centered(c, 2, 60, 104, "THE WARP * WHISPERS", s->now_ms, true);
    wh_glitch_text(c, 32, 112, "BEYOND", s->now_ms, boost, 11u);
    wh_glitch_text(c, 32, 121, "NO GODS", s->now_ms, boost, 29u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
