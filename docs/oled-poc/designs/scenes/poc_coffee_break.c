// Animation: balanced
/*
 * PoC 315 — "Coffee Break" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. The steam and the pulse trace run on now_ms, so the panel
 * breathes while someone types and settles when the board goes quiet. Idle
 * time is now_ms minus last_press_ms as an unsigned difference, saturated at
 * one minute, so a wrap or a stale stamp cannot invent an age.
 *
 * Left:  a tapered cup with rim, brew line, handle and saucer; three steam
 *        squiggles that shorten to nothing over five idle seconds; four steam
 *        pips that go out one by one as the steam runs down.
 * Right: a state card that fills once the idle time passes 20 s ("TAKE A" /
 *        "BREAK") and stays a ruled "BACK TO IT" card while typing, above the
 *        idle seconds, the WPM and a pulse trace that flatlines when idle.
 *
 * Motion: easing family is symmetric (ease_in_out) for the steam drain,
 * decelerate (ease_out) for the card fill and the trace decay, accelerate
 * (ease_in) for the anticipation fade-out.
 * HERO left  = the steam dying away: squiggle length follows an ease_in_out
 *              ramp over the 5 s idle window, the three wisps are staggered
 *              one frame (100 ms) apart, and the four pips drain in sequence,
 *              each through its own 4x4 Bayer density ramp instead of
 *              snapping off.
 * HERO right = the state-card flip at 20 s idle: 500 ms of anticipation (the
 *              ruled text dither-fades out ease-in while a fill hint ramps up
 *              behind it), then the fill ramps 0->16 through Bayer over
 *              300 ms (ease-out) and the knocked-out text lands one frame
 *              (100 ms) after the fill completes (follow-through).
 * SUPPORT    = cup geometry, IDLE/WPM readouts, pulse trace whose amplitude
 *              decays ease-out over 500 ms once typing stops.
 * TEXTURE    = the steam sway drift (sine, 200 ms phase step).
 * All beats are multiples of 100 ms; one wow moment (the card flip).
 */
#include "oled_canvas.h"

#define CB_IDLE_FULL 5000u     /* steam is gone after this much idle time */
#define CB_BREAK     20000u    /* the card flips to the break verdict here */
#define CB_TRACE_Y   96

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
static int ease_out(int t) {          /* decelerate into rest: enters, landings */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: exits, fade-outs */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: ramps */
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

/* Round-rect fill at Bayer density `level` (0..16): solid at 16, empty at 0,
   ordered-dithered in between, so fills can fade instead of snapping. */
static void dither_fill_round_rect(kso_canvas_t *c, int x, int y, int w, int h,
                                   int r, int level) {
    if (level <= 0 || w <= 0 || h <= 0) return;
    if (level >= 16) { kso_fill_round_rect(c, x, y, w, h, r, true); return; }
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    for (int j = 0; j < h; j++) {
        int inset = 0;
        if (j < r) {
            int dy = r - j;
            while (inset < r && (r - inset) * (r - inset) + dy * dy > r * r + r / 2) inset++;
        } else if (j >= h - r) {
            int dy = j - (h - 1 - r);
            while (inset < r && (r - inset) * (r - inset) + dy * dy > r * r + r / 2) inset++;
        }
        for (int i = inset; i < w - inset; i++) {
            if (dither_px(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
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

static uint32_t idle_ms(const kso_state_t *s) {
    uint32_t d = s->now_ms - s->last_press_ms;   /* wrap-safe */
    return d > 60000u ? 60000u : d;
}

/* Circle outline by column: two points per column, no square roots. */
static void ring(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dx = -r; dx <= r; dx++) {
        int dy = 0;
        while (dy < r && (dy + 1) * (dy + 1) + dx * dx <= r * r) dy++;
        kso_px(c, cx + dx, cy - dy, on);
        kso_px(c, cx + dx, cy + dy, on);
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[6];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 5);
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

/* One squiggle: a sine strand that climbs from the rim, segment by segment so
   it stays a continuous wisp. `len` is the number of segments, which is what
   shrinks with the idle time: a quiet cup has no steam at all. The leading
   tip dissolves through a Bayer gate instead of ending on a hard pixel. */
static void steam(kso_canvas_t *c, uint32_t t, int sx, uint32_t seed, int len) {
    int px = sx, py = 66;
    for (int i = 1; i <= len; i++) {
        int x = sx + kso_sin32(t / 200u + (uint32_t)i * 3u + seed) * 2 / 127;
        int y = 66 - i * 2;
        if (i == len && len < 11) {
            if (dither_px(x, y, 8)) kso_px(c, x, y, true);
        } else {
            kso_line(c, px, py, x, y, true);
        }
        px = x;
        py = y;
    }
}

static void cup(kso_canvas_t *c) {
    kso_hline(c, 18, 70, 29, true);                    /* rim */
    kso_hline(c, 21, 71, 23, false);                   /* hollow mouth */
    for (int i = 0; i < 24; i++) {                     /* tapered walls */
        int w = 28 - i / 2;
        int x = 32 - w / 2;
        kso_px(c, x, 72 + i, true);
        kso_px(c, x + w - 1, 72 + i, true);
    }
    kso_hline(c, 24, 96, 16, true);                    /* base */
    kso_hline(c, 20, 74, 25, true);                    /* brew line */
    ring(c, 47, 83, 6, true);                          /* handle */
    kso_hline(c, 12, 99, 41, true);                    /* saucer, two rows */
    kso_hline(c, 19, 101, 27, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle = idle_ms(s);
    uint32_t span = idle > CB_IDLE_FULL ? CB_IDLE_FULL : idle;
    /* Eased steam level: 256 (full) -> 0 (gone) through ease_in_out, so the
       steam thins slowly at first, quickly mid-idle, then gently to nothing. */
    int level = 256 - ease_in_out((int)(span * 256u / CB_IDLE_FULL));
    int len = (level * 11) / 256;                      /* 11 .. 0 segments */

    cup(c);
    /* three wisps staggered one frame (100 ms) apart */
    steam(c, s->now_ms, 25, 0u, len);
    steam(c, s->now_ms + 100u, 32, 11u, len);
    steam(c, s->now_ms + 200u, 39, 23u, len);

    /* Four pips drain in a staggered sequence as the level falls: pip i
       fades through its own Bayer density ramp across one quarter of the
       level range, so they go out one at a time instead of snapping off. */
    for (int i = 0; i < 4; i++) {
        int density = (level - (3 - i) * 64) * 16 / 64;
        if (density > 16) density = 16;
        int x = 20 + i * 8;
        kso_rect(c, x, 33, 3, 3, true);                /* empty-pip outline */
        for (int j = 0; j < 3; j++) {
            for (int k = 0; k < 3; k++) {
                if (dither_px(x + k, 33 + j, density)) kso_px(c, x + k, 33 + j, true);
            }
        }
    }

    kso_draw_text_centered(c, 32, 108, "COFFEE", true);
    kso_draw_text_centered(c, 32, 118, "BREAK", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle = idle_ms(s);
    uint32_t sec = idle / 1000u;
    bool brk = idle >= CB_BREAK;

    if (brk) {
        /* Flip choreography, driven by ms since the 20 s threshold:
           0-300 ms   fill ramps 0->16 through Bayer (ease_out)
           300-400 ms fill holds solid (impact hold)
           400+ ms    knocked-out text lands one frame after the fill
                      completes (follow-through) */
        uint32_t el = idle - CB_BREAK;
        int p = el >= 300u ? 256 : (int)(el * 256u / 300u);
        int density = (ease_out(p) * 16) / 256;
        dither_fill_round_rect(c, 3, 4, 58, 34, 5, density);
        kso_round_rect(c, 3, 4, 58, 34, 5, true);
        if (el >= 400u) {
            kso_draw_text_centered(c, 32, 9, "TAKE A", false);
            kso_draw_text_centered(c, 32, 21, "BREAK", false);
        }
    } else if (idle >= CB_BREAK - 500u) {
        /* Anticipation, 500 ms before the flip: the ruled text dither-fades
           out (ease_in) while a fill hint ramps up behind it. */
        uint32_t el = idle - (CB_BREAK - 500u);        /* 0..500 */
        int p = (int)(el * 256u / 500u);
        int text_density = 16 - (ease_in(p) * 16) / 256;
        int hint = (ease_in(p) * 6) / 256;
        dither_fill_round_rect(c, 3, 4, 58, 34, 5, hint);
        kso_round_rect(c, 3, 4, 58, 34, 5, true);
        kso_hline(c, 8, 9, 48, true);                   /* ruled card */
        kso_hline(c, 8, 33, 48, true);
        dither_text_centered(c, 32, 13, "BACK TO", text_density);
        dither_text_centered(c, 32, 25, "IT", text_density);
    } else {
        kso_round_rect(c, 3, 4, 58, 34, 5, true);
        kso_hline(c, 8, 9, 48, true);                   /* ruled card */
        kso_hline(c, 8, 33, 48, true);
        kso_draw_text_centered(c, 32, 13, "BACK TO", true);
        kso_draw_text_centered(c, 32, 25, "IT", true);
    }

    kso_draw_text(c, 4, 44, "IDLE", true);
    draw_u32(c, 46, 44, sec > 999u ? 999u : sec);
    kso_draw_text(c, 4, 54, "WPM", true);
    draw_u32(c, 46, 54, s->wpm);

    for (int x = 3; x < 61; x += 3) kso_px(c, x, 64, true);
    kso_draw_text(c, 4, 70, "PULSE", true);

    /* Trace: amplitude needs a key inside the last two seconds, the phase comes
       from now_ms on 100 ms frames. Once typing stops the amplitude decays
       ease-out over 500 ms instead of flatlining on one frame. */
    int amp_target = (s->wpm > 0u) ? (int)s->wpm / 7 : 0;
    if (amp_target > 13) amp_target = 13;
    uint32_t quiet = idle > 2000u ? idle - 2000u : 0u;
    int decay = quiet >= 500u ? 0 : 256 - ease_out((int)(quiet * 256u / 500u));
    int amp = (amp_target * decay) / 256;
    int prev = CB_TRACE_Y;
    for (int x = 2; x < 62; x++) {
        int v = kso_sin32(s->now_ms / 100u + (uint32_t)x * 3u) * amp / 127;
        if (v < 0) v /= 4;                              /* flatter trough */
        int y = CB_TRACE_Y - v;
        kso_vline(c, x, y < prev ? y : prev, (y < prev ? prev - y : y - prev) + 1, true);
        prev = y;
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
