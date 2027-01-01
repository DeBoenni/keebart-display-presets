// Animation: always
/*
 * PoC 55 — "Tyranid Swarm" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: about 10 fps while awake. Every pose is derived from the
 * state snapshot, so the swarm needs no retained simulation or mutable
 * static data. WPM changes the crawling clock; right presses are biomass.
 * All creature and terrain shapes are original geometric pixel art.
 *
 * Motion: ease-out on the scuttle sub-steps, gap widening and spawn
 * emergence; ease-in on the emergence-pip fade; Bayer dither for twinkles
 * and pips. HERO: the brood cycle — the sac contracts 1 px in the frame
 * before each spawn (anticipation), then the spawn pushes out on an eased
 * curve with a Bayer-fading emergence pip (follow-through). SUPPORT: the
 * crawling column — each bug eases into every scuttle step instead of
 * teleporting on the clock edge, and the devoured gap widens on an eased
 * curve. Stagger: spawns emerge 800 ms apart on independent cycles.
 * TEXTURE: spores (Bayer twinkle), tendrils and orbiters (continuous loops).
 * Beat durations are multiples of 100 ms.
 *
 * Left:  nine tiny six-pixel bugs crawl right-to-left over a ruined
 *        terrain line. Their legs alternate between two masks, their
 *        bodies wobble on sin32, and a jagged devoured gap widens behind
 *        the column. Small relay, spire, and bunker shapes sit in the path.
 * Right: a bulbous brood synapse pulses above five sine-waving tendrils.
 *        Small bugs orbit the sac while staggered spawns emerge below it;
 *        the BIOMASS counter and segmented gauge follow right_presses.
 */
#include "oled_canvas.h"

#define TY_BUG_COUNT       9
#define TY_TRAVEL          88u
#define TY_GAP_CYCLE       88u
#define TY_GROUND_Y        96
#define TY_SPAWN_CYCLE     2400u
#define TY_SPAWN_ACTIVE    1200u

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

/* Original 6x6 left-facing bug: tail at upper right, body, then two legs.
 * The first four rows are shared; only the last two rows change gait. */
static const uint8_t TY_BUG_A[6] = {
    0x10u, /* ...#.. */
    0x34u, /* ..##.# */
    0x7Cu, /* .##### */
    0xFCu, /* ###### */
    0x48u, /* .#..#. */
    0x84u  /* #....# */
};

static const uint8_t TY_BUG_B[6] = {
    0x10u, /* ...#.. */
    0x34u, /* ..##.# */
    0x7Cu, /* .##### */
    0xFCu, /* ###### */
    0x90u, /* #..#.. */
    0x44u  /* .#...# */
};

static uint32_t ty_hash(uint32_t n) {
    return n * 2654435761u + 97u;
}

/* Higher WPM shortens the clock period, without a zero divisor at max WPM. */
static uint32_t ty_step_rate(uint8_t wpm) {
    uint32_t rate = 112u - (uint32_t)wpm / 3u;
    if (rate < 42u) rate = 42u;
    return rate;
}

/* Unsigned decimal into an 11-byte buffer; returns the first digit. */
static const char *ty_format_u32(char *buf, uint32_t value) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value != 0u);
    return buf + i;
}

/* Each index owns one deterministic position on a wrapping 88-step track.
 * Within each step the bug eases into place (ease-out scuttle) instead of
 * jumping on the clock edge — organic insect motion. */
static int ty_bug_x(const kso_state_t *s, uint32_t step, int i) {
    uint32_t jitter = (ty_hash((uint32_t)i + 19u) >> 24) & 3u;
    uint32_t rate = ty_step_rate(s->wpm);
    uint32_t frac = s->now_ms % rate;
    int eased = ease_out((int)(frac * 256u / rate));
    uint32_t travel = (step + 12u + (uint32_t)i * 9u + jitter) % TY_TRAVEL;
    int pos = (int)travel * 256 - 256 + eased;
    if (pos < 0) pos = 0;
    return 70 - pos / 256;
}

static int ty_bug_y(uint32_t now_ms, int i) {
    int lane = (i % 3) - 1;
    int wobble = (kso_sin32(now_ms / 135u + (uint32_t)i * 5u) * 2) / 127;
    return TY_GROUND_Y - 8 + lane * 2 + wobble;
}

static const uint8_t *ty_bug_frame(uint32_t now_ms, int i) {
    uint32_t gait = now_ms / 115u + (uint32_t)i;
    return (gait & 1u) != 0u ? TY_BUG_B : TY_BUG_A;
}

static void ty_draw_bug(kso_canvas_t *c, int x, int y, uint32_t now_ms, int i) {
    kso_blit_mask(c, x, y, 6, 6, ty_bug_frame(now_ms, i), true);
}

/* Hash-placed spores with a sine twinkle; placement never consumes state. */
static void ty_spores(kso_canvas_t *c, uint32_t now_ms,
                      int top, int bottom, uint32_t seed) {
    int span = bottom - top;
    if (span <= 0) return;
    for (int i = 0; i < 14; i++) {
        uint32_t h = ty_hash((uint32_t)i + seed);
        int x = (int)((h >> 24) & 63u);
        int y = top + (int)((h >> 16) % (uint32_t)span);
        int twinkle = kso_sin32(now_ms / 230u + (uint32_t)i * 3u + seed);
        /* Bayer twinkle: brightness fades through the dither matrix. */
        int opacity = (twinkle + 127) * 16 / 254;
        if (bayer_lit(x, y, opacity)) {
            kso_px(c, x, y, true);
            if (twinkle > 112) {
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
    }
}

/* Three small original structures: relay, stepped spire, and low bunker. */
static void ty_structures(kso_canvas_t *c) {
    kso_rect(c, 4, 81, 14, 15, true);
    kso_fill_rect(c, 7, 76, 8, 5, true);
    kso_vline(c, 11, 68, 8, true);
    kso_line(c, 11, 68, 16, 63, true);
    kso_px(c, 16, 62, true);
    kso_fill_rect(c, 7, 85, 2, 3, false);
    kso_fill_rect(c, 13, 85, 2, 3, false);

    kso_fill_rect(c, 27, 87, 11, 9, true);
    kso_fill_rect(c, 29, 80, 7, 7, true);
    kso_fill_rect(c, 31, 73, 3, 7, true);
    kso_line(c, 32, 73, 27, 67, true);
    kso_line(c, 32, 73, 37, 67, true);
    kso_px(c, 27, 66, true);
    kso_px(c, 37, 66, true);
    kso_fill_rect(c, 30, 89, 2, 3, false);
    kso_fill_rect(c, 34, 89, 2, 3, false);

    kso_fill_round_rect(c, 45, 86, 16, 10, 3, true);
    kso_fill_rect(c, 48, 89, 10, 2, false);
    kso_vline(c, 53, 80, 6, true);
    kso_line(c, 53, 80, 58, 76, true);
    kso_px(c, 58, 75, true);
}

static void ty_ground(kso_canvas_t *c) {
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        uint32_t h = ty_hash((uint32_t)x + 101u);
        kso_px(c, x, TY_GROUND_Y, true);
        if ((h & 3u) != 0u) kso_px(c, x, TY_GROUND_Y + 1, true);
        if ((h & 7u) == 0u) kso_px(c, x, TY_GROUND_Y + 2, true);
        if ((h & 15u) == 0u) kso_px(c, x, TY_GROUND_Y + 4, true);
    }
    for (int i = 0; i < 7; i++) {
        uint32_t h = ty_hash((uint32_t)i + 707u);
        int x = (int)((h >> 24) & 63u);
        int y = TY_GROUND_Y - 2 - (int)((h >> 16) % 3u);
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y, true);
    }
}

/* Clear a ragged vertical wound through ground and the lower structures. */
static void ty_carve_gap(kso_canvas_t *c, int gap_x, int gap_w) {
    int x0 = gap_x < 0 ? 0 : gap_x;
    int x1 = gap_x + gap_w;
    if (x1 > (int)KSO_WIDTH) x1 = (int)KSO_WIDTH;
    for (int x = x0; x < x1; x++) {
        uint32_t h = ty_hash((uint32_t)x + 311u);
        int top = TY_GROUND_Y - 12 - (int)((h >> 24) % 7u);
        int bottom = TY_GROUND_Y + 3 + (int)((h >> 16) & 3u);
        kso_vline(c, x, top, bottom - top + 1, false);
    }
}

/* A segmented radial tendril. The sine bend grows toward its free end. */
static void ty_tendril(kso_canvas_t *c, int cx, int cy, uint32_t base,
                       int length, uint32_t now_ms, uint32_t salt) {
    int dx = kso_sin32(base + 8u);
    int dy = kso_sin32(base);
    int old_x = cx + dx * 10 / 127;
    int old_y = cy + dy * 10 / 127;

    for (int j = 1; j <= 7; j++) {
        int radius = 10 + (length - 10) * j / 7;
        int bend = kso_sin32(now_ms / 155u + salt + (uint32_t)j * 3u) * j / 64;
        int x = cx + dx * radius / 127 - dy * bend / 127;
        int y = cy + dy * radius / 127 + dx * bend / 127;
        kso_line(c, old_x, old_y, x, y, true);
        if ((j & 1) == 0) kso_px(c, x, y, true);
        old_x = x;
        old_y = y;
    }
}

static void ty_tendrils(kso_canvas_t *c, uint32_t now_ms) {
    for (int i = 0; i < 5; i++) {
        ty_tendril(c, 32, 49, 2u + (uint32_t)i * 3u,
                   38 + (i & 1) * 5, now_ms, 3u + (uint32_t)i * 7u);
    }
}

/* Lobed brood sac with a pulsing crown and a dark geometric brood opening.
 * contract is the 1-frame anticipation squeeze before a spawn emerges. */
static void ty_synapse(kso_canvas_t *c, uint32_t now_ms, int contract) {
    int pulse = kso_sin32(now_ms / 210u);
    int radius = 18 + pulse * 2 / 127 - contract;
    int lobe = 7 + (pulse + 127) / 254;
    int side = radius - 2;

    ty_tendrils(c, now_ms);

    kso_fill_circle(c, 32, 47, radius, true);
    kso_fill_circle(c, 32, 57, radius - 4, true);
    kso_fill_circle(c, 32 - side, 55, lobe, true);
    kso_fill_circle(c, 32 + side, 55, lobe, true);
    kso_fill_rect(c, 32 - side, 53, side * 2, 12, true);
    kso_fill_circle(c, 32, 29, lobe, true);
    kso_fill_rect(c, 29, 34, 7, 9, true);

    kso_fill_circle(c, 32, 47, 6, false);
    kso_fill_circle(c, 32, 47, pulse > 80 ? 3 : 2, true);
    kso_fill_circle(c, 32 - side, 53, 2, false);
    kso_fill_circle(c, 32 + side, 53, 2, false);
    kso_fill_circle(c, 24, 39, 2, false);
    kso_fill_circle(c, 40, 39, 2, false);
    kso_hline(c, 26, 62, 13, false);
    kso_vline(c, 32, 58, 8, false);
}

/* Five bugs follow elliptical sine/cosine orbits around the sac. */
static void ty_orbiters(kso_canvas_t *c, uint32_t now_ms) {
    for (int i = 0; i < 5; i++) {
        uint32_t phase = now_ms / 95u + (uint32_t)i * 6u;
        int x = 32 + kso_sin32(phase + 8u) * 30 / 127;
        int y = 49 + kso_sin32(phase) * 27 / 127;
        ty_draw_bug(c, x - 3, y - 3, now_ms, i + 11);
    }
}

/* Staggered young bugs leave the lower sac on independent 2.4 s cycles,
 * 800 ms apart. Emergence eases out; the pip Bayer-fades over 300 ms
 * (follow-through). */
static void ty_spawns(kso_canvas_t *c, uint32_t now_ms) {
    for (int i = 0; i < 3; i++) {
        uint32_t age = (now_ms + (uint32_t)i * 800u) % TY_SPAWN_CYCLE;
        if (age >= TY_SPAWN_ACTIVE) continue;
        int sway = kso_sin32(age / 90u + (uint32_t)i * 5u) * (int)age / 12000;
        int x = 32 + (i - 1) * 10 + sway;
        /* Ease-out emergence: the spawn pushes out quickly, then slows. */
        int y = 64 + ease_out((int)(age * 256u / TY_SPAWN_ACTIVE)) * 26 / 256;
        ty_draw_bug(c, x - 3, y, now_ms, i + 21);
        if (age < 300u) {
            int opacity = 16 - ease_in((int)(age * 256u / 300u)) * 16 / 256;
            int px = 32 + (i - 1) * 10;
            if (bayer_lit(px, 63, opacity)) kso_px(c, px, 63, true);
            if (bayer_lit(px - 1, 64, opacity)) kso_px(c, px - 1, 64, true);
            if (bayer_lit(px + 1, 64, opacity)) kso_px(c, px + 1, 64, true);
        }
    }
}

static void ty_biomass(kso_canvas_t *c, uint32_t presses) {
    char number[11];
    uint32_t capped = presses;
    if (capped > 32u) capped = 32u;
    int fill = (int)(capped * 54u / 32u);

    kso_hline(c, 2, 100, 60, true);
    kso_draw_text_centered(c, 32, 104, "BIOMASS", true);
    kso_draw_text_centered(c, 32, 114, ty_format_u32(number, presses), true);
    kso_rect(c, 3, 123, 58, 5, true);
    if (fill > 0) kso_fill_rect(c, 4, 124, fill, 3, true);
    for (int i = 1; i < 6; i++) kso_vline(c, 4 + i * 9, 124, 3, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t step = s->now_ms / ty_step_rate(s->wpm);
    uint32_t feed = step % TY_GAP_CYCLE;
    int gap_x = ty_bug_x(s, step, 4) + 5;
    /* Ease-out widening: the devoured gap opens quickly, then slows. */
    int gap_w = 5 + ease_out((int)(feed * 256u / TY_GAP_CYCLE)) * 20 / 256;
    char number[11];

    if (gap_x < 0) gap_x = 0;
    if (gap_x > 58) gap_x = 58;

    kso_draw_text_centered(c, 32, 2, "TYRANID", true);
    kso_draw_text_centered(c, 32, 11, "SWARM", true);
    ty_spores(c, s->now_ms, 22, 63, 17u);
    ty_ground(c);
    ty_structures(c);
    ty_carve_gap(c, gap_x, gap_w);

    for (int i = 0; i < TY_BUG_COUNT; i++) {
        ty_draw_bug(c, ty_bug_x(s, step, i), ty_bug_y(s->now_ms, i), s->now_ms, i);
    }

    kso_hline(c, 2, 106, 60, true);
    kso_draw_text_centered(c, 32, 110, "WPM", true);
    kso_draw_text_centered(c, 32, 120, ty_format_u32(number, s->wpm), true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Anticipation: the sac contracts 1 px in the frame before a spawn. */
    bool due = false;
    for (int i = 0; i < 3; i++) {
        uint32_t a = (s->now_ms + (uint32_t)i * 800u) % TY_SPAWN_CYCLE;
        if (a >= TY_SPAWN_CYCLE - 100u) due = true;
    }
    kso_draw_text_centered(c, 32, 2, "SYNAPSE", true);
    kso_draw_text_centered(c, 32, 11, "BROOD", true);
    ty_spores(c, s->now_ms, 20, 31, 71u);
    ty_synapse(c, s->now_ms, due ? 1 : 0);
    ty_orbiters(c, s->now_ms);
    ty_spawns(c, s->now_ms);
    ty_biomass(c, s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
