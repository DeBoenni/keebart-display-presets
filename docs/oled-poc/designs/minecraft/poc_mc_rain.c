// Animation: balanced
/*
 * PoC 960 — "Overworld Rainstorm".
 *
 * Left: slanted rain streaks fall over rolling hills with puddle ripple
 *       rings; every ~7 s a strike inverts the screen for a few frames,
 *       then a delayed jagged bolt burns in. Drop count follows wpm.
 * Right: a dark storm cloud with lighter rain beneath it, a strike
 *        counter and a small bolt icon.
 *
 * Motion pass: puddle ripples expand ease-out instead of linearly; each
 *       strike gets a 1-frame leader-glow anticipation, an eased top-down
 *       bolt burn-in and a dithered fade-out follow-through. Drops
 *       intentionally keep constant terminal fall speed. The ripples, bolt
 *       segments and the whole-screen flash all fade through the 4x4 Bayer
 *       matrix (KMO_BAYER4 / kmo_dither_hline / kmo_fade_out_level) instead
 *       of hard on/off cuts.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define RN_STRIKE_MS 7000u
#define RN_FLASH_MS  300u
#define RN_BOLT_MS   900u

static uint32_t rn_hash(uint32_t i) {
    return (i * 2654435761u + 97u) >> 24;
}

static void rn_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static int rn_hill_y(int x, int base, int amp, uint32_t phase) {
    return base + kso_sin32(phase + (uint32_t)x / 2u) * amp / 127;
}

/* Slanted streaks; each drop loops over [top, top+span) with its own period. */
static void rn_rain(kso_canvas_t *c, uint32_t now, uint32_t salt, int drops,
                    int top, int span, int x0, int xspan, int slant) {
    for (int i = 0; i < drops; i++) {
        uint32_t h = rn_hash((uint32_t)i * 2u + salt);
        uint32_t period = 780u + (h & 7u) * 90u;
        uint32_t age = (now + (h >> 3) * 37u) % period;
        int y = top + (int)(age * (uint32_t)span / period);
        int x = x0 + (int)(h % (uint32_t)xspan) + y / slant;
        kso_line(c, x, y, x - 1, y + 3, true);
    }
}

static void rn_render_left(kso_canvas_t *c, const kso_state_t *s) {
    for (int x = 0; x < 64; x++) {
        int y1 = rn_hill_y(x, 96, 4, 3u);
        int y2 = rn_hill_y(x, 106, 5, 11u);
        kso_px(c, x, y1, true);
        kso_px(c, x, y2, true);
        if ((x & 3) == 0) kso_px(c, x, y2 + 2 + (int)(rn_hash((uint32_t)x) & 3u), true);
    }

    /* Puddle ripple rings expanding along the bottom edge; each fades
       through the Bayer matrix over the last 20 ticks of its cycle. */
    for (int i = 0; i < 3; i++) {
        int cx = 12 + i * 20;
        uint32_t p = (s->now_ms / 110u + (uint32_t)i * 53u) % 220u;
        /* Ease-out expansion: ripples spread fast, then gently settle. */
        int r = kmo_ease_out(p, 220u) * 5 / 1000;
        int y = 121;
        int lvl = p > 200u ? (int)((220u - p) * 16u / 20u) : 16;
        kmo_dither_hline(c, cx - r, y, 2 * r + 1, lvl);
        if (r >= 2) kmo_dither_hline(c, cx - r + 2, y - 1, 2 * r - 3, lvl);
        if (r >= 4) kmo_dither_hline(c, cx - r + 4, y - 2, 2 * r - 7, lvl);
    }

    int drops = 8 + (int)s->wpm / 6;
    if (drops > 44) drops = 44;
    rn_rain(c, s->now_ms, 1u, drops, -4, 116, -4, 70, 4);

    uint32_t sp = s->now_ms % RN_STRIKE_MS;
    if (sp >= RN_STRIKE_MS - 100u) {
        /* Anticipation: 1-frame leader glow at the strike point. */
        uint32_t seed = s->now_ms / RN_STRIKE_MS;
        int ox = 14 + (int)(rn_hash(seed * 7u + 3u) % 36u);
        kso_px(c, ox, 5, true);
        kso_hline(c, ox - 1, 6, 3, true);
    }
    if (sp >= RN_FLASH_MS && sp < RN_BOLT_MS + 200u) {
        /* Delayed jagged bolt: eased top-down burn-in, hold, then segments
           drop out in Bayer order as the density fades (follow-through). */
        uint32_t seed = s->now_ms / RN_STRIKE_MS;
        uint32_t bt = sp - RN_FLASH_MS;
        int segs = 11;
        if (bt < 300u) segs = 1 + kmo_ease_out(bt, 300u) * 10 / 1000;
        int lvl = sp >= RN_BOLT_MS ? kmo_fade_out_level(sp - RN_BOLT_MS, 200u) : 16;
        int px = 14 + (int)(rn_hash(seed * 7u + 3u) % 36u);
        int py = 6;
        for (int k = 0; k < segs; k++) {
            int nx = 14 + (int)(rn_hash(seed * 31u + (uint32_t)k * 13u + 5u) % 36u);
            int ny = 6 + (k + 1) * 9;
            if (KMO_BAYER4[k & 15] < lvl) {
                kso_line(c, px, py, nx, ny, true);
                if (k == 4 || k == 7) kso_line(c, nx, ny, nx + 9, ny - 5, true);
            }
            px = nx;
            py = ny;
        }
    }
    if (sp < RN_FLASH_MS) {
        /* Whole-screen lightning flash: Bayer-dithered invert whose density
           fades out over the 300 ms (was a hard on/off invert). */
        int lvl = kmo_fade_out_level(sp, RN_FLASH_MS);
        for (int y = 0; y < (int)KSO_HEIGHT; y++) {
            for (int x = 0; x < (int)KSO_WIDTH; x++) {
                if (KMO_BAYER4[(y & 3) * 4 + (x & 3)] < lvl) {
                    unsigned idx = ((unsigned)y >> 3) * KSO_WIDTH + (unsigned)x;
                    c->fb[idx] ^= (uint8_t)(1u << ((unsigned)y & 7u));
                }
            }
        }
    }
}

static void rn_render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Dark storm cloud: filled slab with bumps and a flat carved bottom. */
    kso_fill_round_rect(c, 4, 8, 56, 16, 8, true);
    kso_fill_circle(c, 16, 8, 7, true);
    kso_fill_circle(c, 32, 6, 8, true);
    kso_fill_circle(c, 48, 8, 7, true);
    kso_fill_rect(c, 4, 22, 56, 4, false);

    int drops = 5 + (int)s->wpm / 14;
    if (drops > 16) drops = 16;
    rn_rain(c, s->now_ms, 77u, drops, 28, 66, 8, 50, 6);

    /* Strike counter and a small bolt icon. */
    kso_draw_text(c, 4, 104, "STRIKES", true);
    rn_draw_u32(c, 4, 114, s->now_ms / RN_STRIKE_MS);
    kso_line(c, 54, 102, 50, 110, true);
    kso_line(c, 50, 110, 54, 110, true);
    kso_line(c, 54, 110, 51, 118, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) rn_render_left(c, s);
    else rn_render_right(c, s);
}
