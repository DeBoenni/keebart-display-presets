// Animation: balanced
/*
 * PoC 33 — "Coffee Break" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Left is a steaming cup: cup, handle and saucer are static
 * geometry, the two steam wisps are sine curves driven by now_ms. Right is
 * the break verdict: idle time (now_ms - last_press_ms, wrap-safe) picks
 * TAKE A BREAK (>= 5 s since the last press) or BACK TO IT, shown in a
 * scrolling window, next to the idle seconds, WPM and a little hourglass
 * whose sand runs on now_ms.
 *
 * Left:  cup with handle on a saucer, coffee line, two rising steam wisps.
 * Right: break-status marquee, IDLE seconds, WPM, animated hourglass.
 *
 * Inspired by TurtleAnimations legacy/arc_weave.py (rising woven arcs,
 * re-imagined here as steam wisps) and physics/forces.py (gravity-driven
 * falling sand in the hourglass).
 *
 * Motion: easing family is decelerate-first (ease_out) for the steam rise
 * and the sand-pile growth, accelerate (ease_in) for the gravity-driven
 * grain fall, symmetric (ease_in_out) for the steam sway envelope.
 * HERO left  = the two steam wisps: each rises over a 1200 ms cycle with
 *              ease-out segment spacing, sways on a sine arc whose amplitude
 *              breathes through ease_in_out, and dissolves through a 4x4
 *              Bayer fade toward the top; the second wisp is staggered one
 *              frame (100 ms) behind the first.
 * HERO right = the hourglass grain on a 1500 ms cycle: 100 ms anticipation
 *              coil at the top, 700 ms ease-in fall with a dithered motion
 *              trail, then the pile grows through a Bayer density ramp one
 *              frame (100 ms) after landing (follow-through), 200 ms hold.
 * SUPPORT    = cup/saucer anchor, verdict marquee (status marquee, linear by
 *              design), IDLE/WPM readouts. TEXTURE = the steam sway drift.
 * All beats are multiples of 100 ms; one wow moment (the grain drop) per
 * cycle, everything else holds still.
 */
#include "oled_canvas.h"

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

static int ease_in(int t) {           /* accelerate away: exits, gravity */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: repositions */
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

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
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

/* One steam wisp (HERO, left): rises over a 1200 ms cycle. Segments appear
   with ease-out spacing (fast off the cup, slow near the top), sway on a
   sine arc whose amplitude breathes 0..3..0 px through ease_in_out, and
   dissolve through a 4x4 Bayer fade in the upper segments. */
static void steam(kso_canvas_t *c, uint32_t t, int sx, uint32_t seed) {
    uint32_t cyc = t % 1200u;
    int rise = ease_out((int)(cyc * 256u / 1200u));          /* 0..256 */
    int tri = (int)(cyc < 600u ? cyc * 256u / 600u
                               : (1200u - cyc) * 256u / 600u);
    int env = ease_in_out(tri);                              /* 0..256..0 */
    int amp = (env * 3) / 256;                               /* 0..3 px */
    for (int k = 0; k < 12; k++) {
        if (rise < k * 256 / 12) continue;                   /* not risen yet */
        int density = 16 - (k * 16) / 12;                    /* thins with height */
        int x = sx + (kso_sin32(t / 200u + (uint32_t)k * 3u + seed) * amp) / 127;
        int y = 70 - k;
        if (dither_px(x, y, density)) kso_px(c, x, y, true);
        if ((k & 3) == 0 && dither_px(x + 1, y, density - 4)) kso_px(c, x + 1, y, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;

    /* saucer */
    kso_hline(c, 12, 102, 40, true);
    kso_hline(c, 18, 100, 28, true);
    /* cup body + coffee surface */
    kso_round_rect(c, 18, 74, 28, 26, 4, true);
    kso_hline(c, 20, 78, 24, true);
    /* handle */
    ring(c, 48, 86, 5, true);
    /* steam: second wisp staggered one frame (100 ms) behind the first */
    steam(c, t, 27, 0u);
    steam(c, t + 100u, 37, 11u);

    kso_draw_text_centered(c, 32, 112, "COFFEE", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms;
    uint32_t since = 0xFFFFFFFFu;
    if (s->last_press_ms != 0u) since = t - s->last_press_ms;  /* wrap-safe */
    bool brk = since >= 5000u;
    const char *msg = brk ? "TAKE A BREAK" : "BACK TO IT";

    /* verdict in a narrow window so it always scrolls (status marquee) */
    kso_draw_marquee_centered(c, 12, 40, 8, msg, t, true);

    kso_draw_text(c, 4, 24, "IDLE", true);
    uint32_t sec = since / 1000u;
    draw_u32(c, 40, 24, sec > 999u ? 999u : sec);
    kso_draw_text(c, 4, 36, "WPM", true);
    draw_u32(c, 40, 36, s->wpm);

    /* hourglass: frame is static; the grain is the hero on a 1500 ms cycle.
       0-100 ms    anticipation: the grain coils 1 px up at the top
       100-800 ms  ease-in fall (gravity accelerates) + dithered trail
       800-900 ms  impact hold at the neck
       900-1400 ms pile grows through a Bayer density ramp (ease_out),
                   starting one frame after landing (follow-through)
       1400-1500 ms hold: the eye rests before the next grain */
    int cx = 32, top = 84, mid = 101, bot = 118, half = 10;
    kso_hline(c, cx - half, top, 2 * half + 1, true);
    kso_hline(c, cx - half, bot, 2 * half + 1, true);
    kso_line(c, cx - half, top, cx, mid, true);
    kso_line(c, cx + half, top, cx, mid, true);
    kso_line(c, cx, mid, cx - half, bot, true);
    kso_line(c, cx, mid, cx + half, bot, true);

    uint32_t cyc = t % 1500u;
    int gy = top + 2;
    if (cyc < 100u) {
        gy = top + 1;                                       /* anticipation */
    } else if (cyc < 800u) {
        int p = ease_in((int)((cyc - 100u) * 256u / 700u));
        gy = top + 2 + (p * (mid - top - 2)) / 256;         /* gravity fall */
        if (dither_px(cx, gy - 2, 6)) kso_px(c, cx, gy - 2, true);  /* trail */
        if (dither_px(cx, gy - 4, 3)) kso_px(c, cx, gy - 4, true);
    } else {
        gy = mid;                                           /* landed */
    }
    kso_px(c, cx, gy, true);

    if (cyc >= 900u) {
        int p = ease_out((int)((cyc - 900u) * 256u / 500u));
        int pile = (p * 11) / 256;                          /* 0..11 rows */
        int density = (p * 16) / 256;
        for (int j = 0; j < pile; j++) {
            int w = j / 2;
            for (int i = -w; i <= w; i++) {
                if (dither_px(cx + i, bot - 1 - j, density))
                    kso_px(c, cx + i, bot - 1 - j, true);
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
