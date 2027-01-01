// Animation: events
/*
 * PoC 215 — "Manga SFX Pop" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: the SFX word index advances with the total press count, and
 * an impact frame pops for ~900 ms after a press (from last_press_ms vs
 * now_ms); between events the frame is static. The whole choreography is
 * procedural in now_ms inside that 900 ms window.
 *
 * Left:  the current SFX word (DON! / PIKA! / GOGO! / KYAA!) at 3x in two rows;
 *        while popping, a filled impact plate with the word knocked out plus
 *        a jagged starburst around it.
 * Right: the same word persistent at 2x inside a box, the press count big,
 *        and a last-key chip along the bottom.
 *
 * Motion: easing family is decelerate-first (ease_out) for the plate slam,
 * letter pops and ray extension; accelerate (ease_in) for the settle, ray
 * retraction and spark decay; symmetric (ease_in_out) for the plate inset.
 * HERO left = the 900 ms impact choreography after each press:
 *              0-100 ms   anticipation: plate contracts 1 px, word dims to
 *                         half Bayer density
 *              100-300 ms slam: plate inset eases 1->0 (ease_in_out) while
 *                         the fill ramps 0->16 (ease_out); the word's
 *                         letters pop in staggered 100 ms apart, each
 *                         ramping 200 ms ease-out; starburst rays extend
 *                         24->32 px ease-out
 *              300-500 ms impact hold (the one wow moment)
 *              500-700 ms follow-through: rays retract 32->24 ease-in
 *              700-900 ms settle: ray-tip sparks linger and decay ease-in
 *                         while the plate fill fades 16->0 ease-in back to
 *                         the outline card
 * HERO right = the same word at 2x with the same staggered letter pop
 *              inside its box (box contracts 1 px during anticipation).
 * SUPPORT    = HITS counter (telemetry, no overshoot), SFX labels, last-key
 *              chip (static marquee — events mode holds between events).
 * All beats are multiples of 100 ms; letter stagger spans at most 400 ms
 * (5 letters), inside the 500 ms cap.
 */
#include "oled_canvas.h"

#define POP_MS 900u                  /* impact window after a press */

static const char *const WORDS[4] = { "DON!", "PIKA!", "GOGO!", "KYAA!" };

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
static int ease_out(int t) {          /* decelerate into rest: slams, pops */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: settles, decays */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: insets */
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

/* Impact frame: within 900 ms after a press (wrap-safe guard). */
static bool pop_active(const kso_state_t *s) {
    return s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
           (s->now_ms - s->last_press_ms) < POP_MS;
}

/* Integer-scaled 5x7 text with per-letter Bayer density: letter n is drawn
 * at density dens[n] (0 = hidden). on=false knocks the glyphs out of a
 * filled plate through the same gate (dithered knock-out while fading). */
static void draw_text_scale_dens(kso_canvas_t *c, int x, int y, const char *t,
                                 int scale, const int *dens, bool on) {
    for (int n = 0; t[n]; n++) {
        unsigned char u = (unsigned char)t[n];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    for (int j = 0; j < scale; j++) {
                        for (int i = 0; i < scale; i++) {
                            int px = x + n * 6 * scale + col * scale + i;
                            int py = y + row * scale + j;
                            if (dither_px(px, py, dens[n])) kso_px(c, px, py, on);
                        }
                    }
                }
            }
        }
    }
}

/* 3x SFX word in two rows (first 3 glyphs, then the rest), centered, with
 * per-letter density for the staggered pop. */
static void draw_word3(kso_canvas_t *c, const char *w, const int *dens, bool on) {
    char top[4] = { w[0], w[1], w[2], '\0' };
    int n = 0;
    while (w[n]) n++;
    char bot[3];
    int bn = n - 3;
    if (bn > 2) bn = 2;
    for (int i = 0; i < bn; i++) bot[i] = w[3 + i];
    bot[bn] = '\0';
    draw_text_scale_dens(c, 32 - kso_text_width(top) * 3 / 2, 28, top, 3, dens, on);
    if (bn > 0)
        draw_text_scale_dens(c, 32 - kso_text_width(bot) * 3 / 2, 52, bot, 3, dens + 3, on);
}

/* Per-letter pop densities for the impact window: letter i starts at
 * 100 + i*100 ms (1-frame stagger, <= 400 ms span) and ramps 200 ms
 * ease-out; before the window all letters sit at `base`. */
static void word_dens(const char *w, uint32_t since, int base, int *dens) {
    for (int i = 0; w[i]; i++) {
        uint32_t t0 = 100u + (uint32_t)i * 100u;
        if (since < t0) dens[i] = base;
        else if (since >= t0 + 200u) dens[i] = 16;
        else dens[i] = (ease_out((int)((since - t0) * 256u / 200u)) * 16) / 256;
    }
}

/* Decimal into buf (>= 11 bytes); returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v > 0u && i > 0);
    return buf + i;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    const char *w = WORDS[total % 4u];
    bool pop = pop_active(s);
    int dens[5] = {16, 16, 16, 16, 16};

    if (pop) {
        uint32_t since = s->now_ms - s->last_press_ms;
        int inset, fill;
        if (since < 100u) {
            inset = 1;                       /* anticipation: contracted */
            fill = 0;
            for (int i = 0; w[i]; i++) dens[i] = 8;   /* dimmed word */
        } else if (since < 300u) {
            int p = (int)((since - 100u) * 256u / 200u);
            inset = 1 - ease_in_out(p) / 256;         /* 1 -> 0 slam */
            fill = (ease_out(p) * 16) / 256;
            word_dens(w, since, 0, dens);
        } else if (since < 700u) {
            inset = 0;
            fill = 16;                       /* impact hold + ray phase */
            word_dens(w, since, 0, dens);
        } else {
            inset = 0;
            fill = 16 - (ease_in((int)((since - 700u) * 256u / 200u)) * 16) / 256;
            word_dens(w, since, 0, dens);
        }

        /* plate: solid outline always, dithered fill ramping with `fill` */
        int px = 2 + inset, py = 20 + inset, pw = 60 - 2 * inset, ph = 60 - 2 * inset;
        for (int j = 0; j < ph; j++)
            for (int i = 0; i < pw; i++)
                if (dither_px(px + i, py + j, fill)) kso_px(c, px + i, py + j, true);
        kso_rect(c, px, py, pw, ph, true);
        draw_word3(c, w, dens, since < 100u ? true : false);

        /* starburst rays: extend 100-300 ms ease-out, hold, retract
           500-700 ms ease-in; tip sparks linger 700-900 ms (follow-through) */
        if (since >= 100u && since < 700u) {
            int r_out;
            if (since < 300u) {
                int p = (int)((since - 100u) * 256u / 200u);
                r_out = 24 + (ease_out(p) * 8) / 256;
            } else if (since < 500u) {
                r_out = 32;
            } else {
                int p = (int)((since - 500u) * 256u / 200u);
                r_out = 32 - (ease_in(p) * 8) / 256;
            }
            for (int k = 0; k < 16; k++) {
                int a = (k * 32) / 16;
                int ux = kso_sin32((uint32_t)a);
                int uy = -kso_sin32((uint32_t)a + 8u);
                int r1 = (k & 1) ? r_out : 24 + (r_out - 24) / 2;
                kso_line(c, 32 + ux * 24 / 127, 50 + uy * 24 / 127,
                            32 + ux * r1 / 127, 50 + uy * r1 / 127, true);
            }
        } else if (since >= 700u) {
            int p = (int)((since - 700u) * 256u / 200u);
            int density = 16 - (ease_in(p) * 16) / 256;
            for (int k = 0; k < 16; k += 2) {
                int a = (k * 32) / 16;
                int ux = kso_sin32((uint32_t)a);
                int uy = -kso_sin32((uint32_t)a + 8u);
                int sx = 32 + ux * 32 / 127, sy = 50 + uy * 32 / 127;
                if (dither_px(sx, sy, density)) kso_px(c, sx, sy, true);
            }
        }
    } else {
        kso_rect(c, 2, 20, 60, 60, true);
        draw_word3(c, w, dens, true);
    }

    kso_draw_text_centered(c, 32, 4, "SFX POP", true);
    kso_draw_text_centered(c, 32, 92, w, true);
    char buf[11];
    kso_draw_text(c, 4, 112, "HITS", true);
    kso_draw_text(c, 32, 112, fmt_u32(buf, total), true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    const char *w = WORDS[total % 4u];
    bool pop = pop_active(s);
    int dens[5] = {16, 16, 16, 16, 16};
    int inset = 0;

    if (pop) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 100u) {
            inset = 1;                               /* anticipation */
            for (int i = 0; w[i]; i++) dens[i] = 8;
        } else {
            word_dens(w, since, 0, dens);           /* staggered letter pop */
        }
    }

    /* persistent word at 2x inside a box (contracts 1 px on anticipation) */
    kso_rect(c, 1 + inset, 8 + inset, 62 - 2 * inset, 26 - 2 * inset, true);
    draw_text_scale_dens(c, 32 - kso_text_width(w), 14 + inset, w, 2, dens, true);

    /* press count, 3x when it fits the 56 px content width (telemetry) */
    char buf[11];
    const char *num = fmt_u32(buf, total);
    int sc = kso_text_width(num) * 3 > 56 ? 2 : 3;
    int ndens[11];
    for (int i = 0; i < 11; i++) ndens[i] = 16;
    kso_draw_text(c, 4, 44, "HITS", true);
    draw_text_scale_dens(c, 32 - kso_text_width(num) * sc / 2, 52, num, sc, ndens, true);

    /* last-key chip (static marquee: events mode holds between events) */
    kso_round_rect(c, 2, 92, 60, 20, 5, true);
    const char *key = s->last_key[0] ? s->last_key : "READY";
    kso_draw_marquee_centered(c, 5, 54, 99, key, 0u, true);
    kso_draw_text_centered(c, 32, 120, "SFX", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
