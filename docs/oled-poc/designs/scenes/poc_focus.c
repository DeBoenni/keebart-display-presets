// Animation: balanced
/*
 * PoC 224 — "Focus Mode" (OLED 64x128, Sofle Choc Pro).
 *
 * Do-not-disturb face. Pure function of the state snapshot: zero
 * mutable state, no statics. "Idle" means no key press for more than
 * 20 s (last_press_ms == 0 counts as idle since boot); the recency
 * subtraction now_ms - last_press_ms is wrap-safe unsigned.
 *
 * Left:  idle: big crescent moon + FOCUS + dim twinkling stars.
 *        active: the last key drawn big, with a press choreography that
 *        plays for 600 ms after each press.
 * Right: idle mm:ss counter (blinking colon), or ACTIVE + ms since the
 *        last press; lock padlock glyphs, held-modifier chips, WPM.
 *
 * Motion: easing family is decelerate-first (ease_out) for the key landing
 * and the label/star ignitions, accelerate (ease_in) for the star decays,
 * symmetric (ease_in_out) for the moon halo breathing.
 * HERO active = the last-key glyph on a 600 ms press choreography:
 *              0-100 ms anticipation (glyph dips 1 px at half Bayer
 *              density), 100-300 ms eased landing (rises 1 px, density
 *              ramps 8->16 ease-out), 300-400 ms impact hold, 400-600 ms
 *              the LAST KEY label fades in one frame after the glyph
 *              lands (follow-through), then steady.
 * HERO idle   = the crescent moon with a breathing halo: a dithered ring
 *              whose density oscillates 0..10..0 through ease_in_out on a
 *              2000 ms cycle.
 * SUPPORT     = ACTIVE/idle readouts, blinking colon (500 ms) and dot
 *              (200 ms) — status blinkers stay binary by design.
 * TEXTURE     = eight stars twinkling on 600 ms cycles, staggered 100 ms
 *              apart (wrapped at 500 ms), each igniting ease-out and
 *              decaying ease-in through a Bayer gate.
 * All beats are multiples of 100 ms; one wow moment (the key landing).
 */
#include "oled_canvas.h"

#define IDLE_MS 20000u

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: landings */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: decays, exits */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: breathing */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

static bool is_idle(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return true;
    return (s->now_ms - s->last_press_ms) > IDLE_MS;
}

static uint32_t since_press(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return s->now_ms;
    return s->now_ms - s->last_press_ms;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* 5x7 glyph scaled by `scale`, top-left at (x, y) */
static void big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

/* Same glyph through a Bayer density gate (0..16) for dithered landings. */
static void big_char_dither(kso_canvas_t *c, int x, int y, char ch, int scale, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                for (int j = 0; j < scale; j++) {
                    for (int i = 0; i < scale; i++) {
                        int px = x + col * scale + i;
                        int py = y + row * scale + j;
                        if (dither_px(px, py, level)) kso_px(c, px, py, true);
                    }
                }
            }
        }
    }
}

/* Centered text drawn through a Bayer density gate (dithered fades). */
static void dither_text_centered(kso_canvas_t *c, int cx, int y,
                                 const char *text, int level) {
    int x = cx - kso_text_width(text) / 2;
    for (const char *p = text; *p; p++, x += 6) {
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) && dither_px(x + col, y + row, level))
                    kso_px(c, x + col, y + row, true);
            }
        }
    }
}

static void mod_chip(kso_canvas_t *c, int x, int y, bool held, const char *label) {
    if (held) {
        kso_fill_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, false);
    } else {
        kso_round_rect(c, x, y, 14, 10, 3, true);
        kso_draw_text_centered(c, x + 7, y + 2, label, true);
    }
}

/* padlock glyph, 9x9 at (x, y) */
static void padlock(kso_canvas_t *c, int x, int y, bool locked) {
    if (locked) kso_fill_rect(c, x, y + 3, 9, 6, true);
    else kso_rect(c, x, y + 3, 9, 6, true);
    kso_px(c, x + 2, y + 2, true);
    kso_px(c, x + 6, y + 2, true);
    kso_px(c, x + 1, y + 1, true);
    kso_px(c, x + 7, y + 1, true);
    kso_px(c, x + 2, y, true);
    kso_px(c, x + 3, y, true);
    kso_px(c, x + 4, y, true);
    kso_px(c, x + 5, y, true);
    kso_px(c, x + 6, y, true);
    if (locked) kso_px(c, x + 4, y + 5, false);         /* keyhole */
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (is_idle(s)) {
        static const uint8_t SX[8] = {6, 15, 24, 48, 57, 42, 9, 52};
        static const uint8_t SY[8] = {10, 20, 8, 12, 22, 16, 28, 30};
        /* Stars (TEXTURE): 600 ms twinkle cycles staggered 100 ms apart
           (wrapped at 500 ms), igniting ease-out, decaying ease-in. */
        for (int i = 0; i < 8; i++) {
            uint32_t local = (now - (uint32_t)(i % 5) * 100u) % 600u;
            int density;
            if (local < 100u) {
                density = (ease_out((int)(local * 256u / 100u)) * 16) / 256;
            } else if (local < 200u) {
                density = ((256 - ease_in((int)((local - 100u) * 256u / 100u))) * 16) / 256;
            } else {
                continue;
            }
            int x = (int)SX[i], y = (int)SY[i];
            if (dither_px(x, y, density)) kso_px(c, x, y, true);
            if (density >= 12) {                       /* full star arms */
                kso_px(c, x - 1, y, true);
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y - 1, true);
                kso_px(c, x, y + 1, true);
            }
        }
        /* Crescent moon (HERO when idle) with a breathing dithered halo:
           density oscillates 0..10..0 through ease_in_out, 2000 ms cycle.
           The halo is drawn first so the crescent carve erases its inner
           edge cleanly. */
        uint32_t cyc = now % 2000u;
        int tri = (int)(cyc < 1000u ? cyc * 256u / 1000u
                                    : (2000u - cyc) * 256u / 1000u);
        int halo = (ease_in_out(tri) * 10) / 256;
        for (int a = 0; a < 32; a++) {
            int hx = 30 + (kso_sin32((uint32_t)a) * 18) / 127;
            int hy = 52 - (kso_sin32((uint32_t)(a + 8u)) * 18) / 127;
            if (dither_px(hx, hy, halo)) kso_px(c, hx, hy, true);
        }
        kso_fill_circle(c, 30, 52, 15, true);
        kso_fill_circle(c, 37, 46, 13, false);         /* crescent carve */
        kso_draw_text_centered(c, 32, 80, "FOCUS", true);
        kso_draw_text_centered(c, 32, 92, "DO NOT", true);
        kso_draw_text_centered(c, 32, 102, "DISTURB", true);
    } else {
        uint32_t since = since_press(s);
        kso_draw_text_centered(c, 32, 14, "ACTIVE", true);
        char k = s->last_key[0] ? s->last_key[0] : '?';
        /* Key-press choreography (HERO), 600 ms from the press:
           0-100 ms    anticipation: glyph dips 1 px at half density
           100-300 ms  eased landing: rises 1 px, density ramps 8->16
           300-400 ms  impact hold
           400-600 ms  LAST KEY label fades in, one frame after the glyph
                       lands (follow-through)
           600+ ms     steady state */
        int gy = 38;
        int density = 16;
        if (since < 100u) {
            gy = 39;                                   /* anticipation dip */
            density = 8;
        } else if (since < 300u) {
            int p = ease_out((int)((since - 100u) * 256u / 200u));
            density = 8 + (p * 8) / 256;               /* 8 -> 16 */
        }
        big_char_dither(c, 22, gy, k, 4, density);
        int label_density = 16;
        if (since < 400u) label_density = 0;
        else if (since < 600u)
            label_density = (ease_out((int)((since - 400u) * 256u / 200u)) * 16) / 256;
        if (label_density > 0)
            dither_text_centered(c, 32, 84, "LAST KEY", label_density);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now = s->now_ms;
    if (is_idle(s)) {
        uint32_t sec = since_press(s) / 1000u;
        if (sec > 5999u) sec = 5999u;
        int mm = (int)(sec / 60u);
        int ss = (int)(sec % 60u);
        char t[6] = {
            (char)('0' + (mm / 10) % 10),
            (char)('0' + mm % 10),
            ':',
            (char)('0' + (ss / 10) % 10),
            (char)('0' + ss % 10),
            '\0'
        };
        kso_draw_text_centered(c, 32, 2, "FOCUS", true);
        bool colon = ((now / 500u) & 1u) == 0u;       /* blinking colon */
        int x = 32 - (5 * 12 - 2) / 2;
        for (int i = 0; i < 5; i++) {
            if (i == 2) {
                if (colon) {
                    kso_fill_rect(c, x + 3, 21, 4, 4, true);
                    kso_fill_rect(c, x + 3, 27, 4, 4, true);
                }
            } else {
                big_char(c, x, 16, t[i], 2, true);
            }
            x += 12;
        }
        kso_draw_text_centered(c, 32, 38, "IDLE", true);
    } else {
        uint32_t since = since_press(s);
        kso_draw_text_centered(c, 32, 2, "ACTIVE", true);
        if (((now / 100u) & 1u) == 0u) kso_hline(c, 8, 12, 48, true);
        kso_draw_text(c, 2, 20, "MS", true);
        draw_u32(c, 20, 20, since);
        if (((now / 200u) & 1u) == 0u) kso_fill_circle(c, 32, 36, 4, true);
        kso_draw_text_centered(c, 32, 44, "TYPING", true);
    }

    kso_draw_text(c, 2, 56, "LOCKS", true);
    padlock(c, 8, 66, (s->locks & KSO_LOCK_CAPS) != 0);
    padlock(c, 28, 66, (s->locks & KSO_LOCK_NUM) != 0);
    padlock(c, 48, 66, (s->locks & KSO_LOCK_SCROLL) != 0);
    kso_draw_text(c, 10, 80, "C", true);
    kso_draw_text(c, 30, 80, "N", true);
    kso_draw_text(c, 50, 80, "S", true);

    kso_draw_text(c, 2, 92, "MODS", true);
    mod_chip(c, 2, 102, (s->mods & KSO_MOD_CTRL) != 0, "C");
    mod_chip(c, 17, 102, (s->mods & KSO_MOD_SHIFT) != 0, "S");
    mod_chip(c, 32, 102, (s->mods & KSO_MOD_ALT) != 0, "A");
    mod_chip(c, 47, 102, (s->mods & KSO_MOD_GUI) != 0, "G");

    kso_draw_text(c, 2, 119, "WPM", true);
    draw_u32(c, 26, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
