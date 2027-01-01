// Animation: balanced
/*
 * PoC 213 — "Kirakira Sparkles" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the sparkles twinkle continuously. A recent keypress flashes
 * every sparkle to full size; wpm scales how many sparkles are out.
 *
 * Left:  screentone-dot gradient sky (denser at the top) with up to 12
 *        four-point sparkles twinkling; a press flashes them all at once.
 * Right: one giant 3-frame sparkle pulsing over a small cat sprite, a few
 *        static stars, and a WPM strip along the bottom.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms.
 *   HERO    — right: the giant sparkle pulses every 1200 ms: 100 ms
 *             anticipation crouch (size 3), 400 ms ease-out swell to size 11,
 *             200 ms hold, 500 ms ease-in-out settle back to rest; extra
 *             diagonal rays fade in through Bayer dither at full size.
 *             left: the keypress flash — sparkles light in staggered groups
 *             100 ms apart (cap 500 ms), hold 300 ms, then fade out over
 *             300 ms through Bayer dither (follow-through).
 *   SUPPORT — the twinkling sparkles: size follows a sine (naturally eased)
 *             and brightness is a Bayer dither density, not binary on/off.
 *   TEXTURE — the screentone sky stays a still anchor; the right-side stars
 *             twinkle through Bayer dither on quantized 300 ms sines.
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

/* ms since the last press; saturates when no usable timestamp exists. */
static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u || s->now_ms < s->last_press_ms) return 60000u;
    return s->now_ms - s->last_press_ms;
}

/* Four-point sparkle: plus with diagonal tips, arm length s, drawn through
 * Bayer dither so `level` reads as brightness (0..16). */
static void sparkle(kso_canvas_t *c, int cx, int cy, int s, int level) {
    for (int d = -s; d <= s; d++) {
        px_dither(c, cx + d, cy, level);
        px_dither(c, cx, cy + d, level);
    }
    int d = s / 2 + 1;
    px_dither(c, cx - d, cy - d, level);
    px_dither(c, cx + d, cy - d, level);
    px_dither(c, cx - d, cy + d, level);
    px_dither(c, cx + d, cy + d, level);
}

/* Screentone dot field, denser toward the top of the 96 px sky band.
 * Static anchor (TEXTURE): the eye needs a home. */
static void screentone(kso_canvas_t *c) {
    for (int y = 0; y < 96; y += 3) {
        int t = (96 - y) * 2;                        /* 2..192 */
        for (int x = 0; x < (int)KSO_WIDTH; x += 3) {
            unsigned h = (unsigned)x * 37u + (unsigned)y * 17u + 11u;
            if ((int)(h % 200u) < t) kso_px(c, x, y, true);
        }
    }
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

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    screentone(c);

    uint32_t flash_age = since_press(s);
    int count = 4 + (int)s->wpm / 16;               /* 4..12 */
    if (count > 12) count = 12;
    for (int i = 0; i < count; i++) {
        uint32_t h = (uint32_t)i * 2654435761u + 999u;
        int sx = 4 + (int)((h >> 20) % 56u);
        int sy = 6 + (int)((h >> 12) % 78u);
        int sz, level;
        /* press flash: staggered groups of 5 start 100 ms apart (cap 500 ms),
         * hold 300 ms, then fade out over 300 ms (follow-through) */
        uint32_t delay = (uint32_t)(i % 5) * 100u;
        if (flash_age >= delay && flash_age - delay < 600u) {
            uint32_t local = flash_age - delay;
            sz = 3;
            level = local < 300u ? 16
                                 : 16 - (int)((local - 300u) * 16u / 300u);
        } else {
            /* twinkle: sinusoidal size (naturally eased) + Bayer density */
            int tw = kso_sin32(s->now_ms / 200u + (uint32_t)i * 7u);
            sz = 1 + (tw + 127) / 85;                /* 1..3 */
            level = 8 + (tw + 127) * 8 / 254;        /* 8..16 */
        }
        sparkle(c, sx, sy, sz, level);
    }

    kso_draw_text_centered(c, 32, 110, "KIRA KIRA", true);
    kso_draw_text(c, 4, 120, "WPM", true);
    draw_wpm3(c, 26, 120, s->wpm);
}

/* Small cat inside a 16x11 box at (x, y). Static anchor — not animated. */
static void cat(kso_canvas_t *c, int x, int y) {
    kso_round_rect(c, x + 2, y + 3, 12, 8, 3, true);            /* head */
    kso_line(c, x + 3, y + 4, x + 1, y, true);                  /* ears */
    kso_line(c, x + 4, y + 2, x + 3, y + 4, true);
    kso_line(c, x + 13, y + 4, x + 15, y, true);
    kso_line(c, x + 12, y + 2, x + 13, y + 4, true);
    kso_px(c, x + 5, y + 6, true);                              /* eyes */
    kso_px(c, x + 10, y + 6, true);
    kso_px(c, x + 7, y + 8, true);                              /* mouth */
    kso_px(c, x + 8, y + 8, true);
    kso_hline(c, x - 1, y + 6, 3, true);                       /* whiskers */
    kso_hline(c, x + 16, y + 6, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "KIRA", true);

    /* background stars twinkle through Bayer dither (TEXTURE) */
    for (int i = 0; i < 8; i++) {
        uint32_t h = (uint32_t)i * 748796421u + 55u;
        int x = 3 + (int)((h >> 20) % 58u);
        int y = 14 + (int)((h >> 12) % 18u);
        int level = 8 + kso_sin32(s->now_ms / 300u + (uint32_t)i * 5u) * 8 / 127;
        px_dither(c, x, y, level);
    }

    /* HERO: giant sparkle pulse every 1200 ms — 100 ms anticipation crouch,
     * 400 ms ease-out swell, 200 ms hold, 500 ms ease-in-out settle. */
    uint32_t pc = s->now_ms % 1200u;
    int sz;
    if (pc < 100u) {                       /* anticipation: crouch small */
        sz = 3;
    } else if (pc < 500u) {                /* swell, ease-out: 3 -> 11 */
        int t = ease_out((int)((pc - 100u) * 256u / 400u));
        sz = 3 + (8 * t) / 256;
    } else if (pc < 700u) {                /* hold at full size */
        sz = 11;
    } else {                               /* settle, ease-in-out: 11 -> 4 */
        int t = ease_in_out((int)((pc - 700u) * 256u / 500u));
        sz = 11 - (7 * t) / 256;
    }
    sparkle(c, 32, 48, sz, 16);
    if (sz >= 9) {                         /* rays fade in with size (dither) */
        int level = (sz - 8) * 4;
        for (int k = 2; k <= 5; k++) {
            px_dither(c, 32 - k, 48 - k, level);
            px_dither(c, 32 + k, 48 - k, level);
            px_dither(c, 32 - k, 48 + k, level);
            px_dither(c, 32 + k, 48 + k, level);
        }
    }

    cat(c, 24, 92);
    kso_hline(c, 0, 108, (int)KSO_WIDTH, true);
    kso_draw_text(c, 4, 116, "WPM", true);
    draw_wpm3(c, 26, 116, s->wpm);
    const char *key = s->last_key[0] ? s->last_key : "-";
    kso_draw_text(c, 46, 116, key, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
