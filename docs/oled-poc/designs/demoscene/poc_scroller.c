// Animation: always
/*
 * PoC — "Cracktro Scroller" (OLED 64x128, Sofle Choc Pro).
 *
 * Always-animated at ~10 fps: pure demo-scene eye candy, stateless and fully
 * deterministic from now_ms + the live state (no persistent statics at all).
 *
 * Left:  KEEBART as a two-row blocky logo — 3x-scaled 5x7 glyphs at 16 px
 *        pitch, each glyph bobbing on its own sine — above three checkered
 *        raster bars (checker parity x + y + now_ms/100) that sway up and
 *        down via kso_sin32; the sway amplitude grows with wpm. Status
 *        strip: layer name (marquee-clipped) + WPM digits.
 * Right: a classic sine scroller — "GREETZ TO ALL TYPISTS ... KEEBART
 *        RULEZ" winding leftwards through mid-screen, glyph y following a
 *        travelling sine — over a diamond sprite riding a lissajous path
 *        (two kso_sin32 axes at different periods), its trail length
 *        following total key presses. Status strip: last key + held mods.
 *
 * Motion: all clocks quantized to 100ms frames. Hero event: every 5000ms a
 * wave pulse travels across the logo glyphs — each glyph dips 1px
 * (anticipation) then arcs up 8px and settles on ease-out/ease-in curves,
 * staggered 100ms per glyph (capped at 400ms). Support: the raster bars
 * sway with a 100ms-per-bar lag so they settle after the logo
 * (follow-through). Texture: the sprite's trail dots fade with age via
 * Bayer dither (level 16-4k) instead of solid squares. The status marquee
 * and text scroller stay linear per MOTION_SPEC (continuous scroll).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* ---------------- 3x-scaled blocky logo (left half) ---------------- */

/* One 5x7 glyph blown up to 15x21 (each font pixel becomes a 3x3 block). */
static void draw_big_char(kso_canvas_t *c, int x, int y, char ch) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 3, y + row * 3, 3, 3, true);
            }
        }
    }
}

/* Traveling logo pulse every 5000ms: 100ms anticipation dip (+1px down),
 * then an 8px arc up on ease-out and a settle on ease-in. Staggered 100ms
 * per glyph index (capped at 400ms). Returns a y offset in px. */
static int logo_pulse(uint32_t now, int idx) {
    int t = (int)(now % 5000u) - (idx % 5) * 100;
    if (t < 0 || t >= 700) return 0;
    if (t < 100) return 1;                                            /* dip */
    if (t < 400) return -(int)kmo_ease_out((uint32_t)(t - 100), 300u) * 8 / 1000;
    return -(8 - (int)kmo_ease_in((uint32_t)(t - 400), 300u) * 8 / 1000);
}

/* A row of 3x glyphs at 16 px pitch; glyph i bobs on sine phase idx*3 +
 * ms/300 plus the traveling hero pulse. */
static void draw_logo_row(kso_canvas_t *c, const char *txt, int x_first,
                          int top, uint32_t ms, int idx_base) {
    int x = x_first;
    for (int i = 0; txt[i] != '\0'; i++) {
        int bob = kso_sin32((uint32_t)(idx_base + i) * 3u + ms / 300u) * 12 / 127;
        draw_big_char(c, x, top + bob + logo_pulse(ms, idx_base + i), txt[i]);
        x += 16;
    }
}

/* Three checkered raster bars swaying up and down; sway grows with wpm.
 * Follow-through: bar k lags 100ms per index so the bars settle after the
 * logo pulse. */
static void draw_raster_bars(kso_canvas_t *c, const kso_state_t *s) {
    static const int BASE[3] = {103, 112, 121};
    int w = s->wpm > 120 ? 120 : (int)s->wpm;
    int amp = 1 + w / 60;                    /* 1..3 px of sway */
    if (amp > 3) amp = 3;
    for (int k = 0; k < 3; k++) {
        uint32_t tk = s->now_ms >= (uint32_t)k * 100u
                    ? s->now_ms - (uint32_t)k * 100u : 0u;
        int yc = BASE[k] + kso_sin32(tk / 200u + (uint32_t)k * 11u) * amp / 127;
        int checker = (int)(tk / 100u);
        for (int dy = -3; dy <= 3; dy++) {
            int y = yc + dy;
            for (int x = 0; x < (int)KSO_WIDTH; x++) {
                if (((x + y + checker) & 1) != 0) kso_px(c, x, y, true);
            }
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* status strip: layer name clipped to the left 38 px, WPM at the right */
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 38, 0, lname, s->now_ms, true);
    char n[4] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };
    kso_draw_text(c, 46, 0, n, true);

    /* blocky KEEBART logo: KEEB / ART rows, glyph indices run 0..6 */
    draw_logo_row(c, "KEEB", 0, 19, s->now_ms, 0);
    draw_logo_row(c, "ART", 8, 64, s->now_ms, 4);

    draw_raster_bars(c, s);
}

/* ---------------- sine scroller + sprite (right half) ---------------- */

static const char MSG[] =
    "GREETZ TO ALL TYPISTS - KEEP ON TYPING - KEEBART RULEZ";

static const uint8_t SPRITE_DIAMOND[8] = {
    0x18, 0x3C, 0x7E, 0xFF, 0x7E, 0x3C, 0x18, 0x00
};

/* Lissajous path point (sprite top-left) at time ms: two sines on
 * quantized 100ms/200ms clocks. */
static void sprite_pos(uint32_t ms, int *x, int *y) {
    *x = 32 + kso_sin32(ms / 100u) * 23 / 127;      /* 9..55, +8 <= 63 */
    *y = 100 + kso_sin32(ms / 200u + 8u) * 16 / 127; /* 84..116, +8 <= 124 */
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* status strip: last key clipped to the left 38 px, mods right-aligned */
    if (s->last_key[0]) {
        kso_draw_marquee_centered(c, 0, 38, 0, s->last_key, s->now_ms, true);
    }
    char m[5];
    int mi = 0;
    if (s->mods & KSO_MOD_CTRL)  m[mi++] = 'C';
    if (s->mods & KSO_MOD_SHIFT) m[mi++] = 'S';
    if (s->mods & KSO_MOD_ALT)   m[mi++] = 'A';
    if (s->mods & KSO_MOD_GUI)   m[mi++] = 'G';
    m[mi] = '\0';
    if (mi > 0) kso_draw_text(c, 63 - kso_text_width(m), 0, m, true);

    /* dotted divider between the scroller zone and the sprite playground */
    for (int x = 1; x < (int)KSO_WIDTH; x += 3) kso_px(c, x, 80, true);

    /* sine scroller: head pixel position from the quantized clock, wraps
     * with a gap (linear scroll is correct for a marquee per MOTION_SPEC) */
    int len = (int)strlen(MSG);
    int period = len * 6 - 1 + (int)KSO_WIDTH + 24;
    int x_first = (int)KSO_WIDTH - (int)((s->now_ms / 100u * 4u) % (uint32_t)period);
    for (int i = 0; i < len; i++) {
        int x = x_first + i * 6;
        if (x < -5) continue;                 /* fully off the left edge */
        if (x > (int)KSO_WIDTH - 1) break;     /* rest is further right */
        int y = 40 + kso_sin32((uint32_t)(i * 2) + s->now_ms / 300u) * 30 / 127;
        kso_draw_char(c, x, y, MSG[i], true);  /* glyphs clip at the edge */
    }

    /* diamond sprite on a lissajous path; trail length follows presses.
     * Texture: trail dots fade with age via Bayer dither (level 16-4k). */
    uint32_t presses = s->left_presses + s->right_presses;
    int ghosts = 1 + (int)(presses % 3u);
    /* a fresh keypress lights up one extra trail dot */
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
        s->now_ms - s->last_press_ms < 900u) {
        ghosts++;
    }
    for (int k = ghosts; k >= 1; k--) {
        uint32_t bt = s->now_ms >= (uint32_t)k * 300u
                    ? s->now_ms - (uint32_t)k * 300u : 0u;
        int gx, gy;
        sprite_pos(bt, &gx, &gy);
        int level = 16 - k * 4;
        kmo_dither_px(c, gx + 3, gy + 3, level);
        kmo_dither_px(c, gx + 4, gy + 4, level);
    }
    int sx, sy;
    sprite_pos(s->now_ms, &sx, &sy);
    kso_blit_mask(c, sx, sy, 8, 8, SPRITE_DIAMOND, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
