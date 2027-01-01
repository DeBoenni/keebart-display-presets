// Animation: always
/*
 * PoC 952 — "Redstone Dust Run" (OLED 64x128, Sofle Choc Pro).
 * Left:  a redstone wire lies on a block grid and a signal pulse travels it,
 *        lighting each dust segment in turn with a fading tail; speed follows wpm.
 * Right: four repeaters sit on a second wire; each stage delays the pulse one
 *        extra step, shown as staggered lamps above tick-marked bodies.
 *
 * Motion: fresh ignitions pop a 1-frame spark pixel above newly-lit segments
 * and repeater lamps (ease-out-back overshoot). The right-side pulse head
 * ripples ±1px vertically on a sine (ambient texture). Repeater staging
 * already provides 100ms-scale stagger via per-stage delay. The signal tail
 * and lamp brightness fade by Bayer-dithered density proportional to signal
 * strength (kmo_dither_px) instead of hard on/off tiers, and the ignition
 * sparks fade in through the same matrix.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define RD_SEG_N   13
#define RD_PITCH   4
#define RD_X0      8
#define RD_SPAN    (RD_SEG_N * RD_PITCH)
#define RD_TAIL    14
#define RD_CYCLE   (RD_SPAN + RD_TAIL + 8u)
#define RD_WIRE_Y  92
#define RD_RP_Y    78
#define RD_RP_N    4

static const char *const RD_TICKS[RD_RP_N] = { "1T", "2T", "3T", "4T" };

/* Pulse front in wire px; wrap-safe, speed scales with wpm (3 + wpm/3 px/s). */
static uint32_t rd_front_px(const kso_state_t *s) {
    uint32_t speed = 3u + (uint32_t)s->wpm / 3u;
    return (s->now_ms / 1000u) * speed + (s->now_ms % 1000u) * speed / 1000u;
}

/* Signal strength 0..RD_TAIL at wire offset x0 behind the pulse head. */
static int rd_signal(uint32_t front, int x0) {
    int d = (int)(front % RD_CYCLE) - x0;
    if (d < 0) d += (int)RD_CYCLE;
    if (d > RD_TAIL) return 0;
    return RD_TAIL - d;
}

static void rd_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void rd_top_band(kso_canvas_t *c, const char *title) {
    kso_fill_rect(c, 0, 0, 64, 14, false);
    kso_hline(c, 0, 13, 64, true);
    kso_draw_text_centered(c, 32, 3, title, true);
}

static void rd_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t front = rd_front_px(s);

    /* Block grid, dotted so the wire on top stays readable. */
    for (int gx = 16; gx < 64; gx += 16)
        for (int y = 16; y < 112; y += 2) kso_px(c, gx, y, true);
    for (int gy = 32; gy < 112; gy += 16)
        for (int x = 0; x < 64; x += 2) kso_px(c, x, gy, true);

    /* Powered source block feeding the wire from the left edge. */
    kso_rect(c, 1, 85, 6, 15, true);
    kso_px(c, 3, 89, true);
    kso_px(c, 4, 91, true);
    kso_px(c, 3, 93, true);

    /* Wire baseline is dotted; lit segments paint over it by strength. */
    for (int x = RD_X0; x < RD_X0 + RD_SPAN; x += 2) kso_px(c, x, RD_WIRE_Y, true);
    for (int i = 0; i < RD_SEG_N; i++) {
        int x0 = RD_X0 + i * RD_PITCH;
        int sig = rd_signal(front, x0);
        if (sig > 0) {
            /* Tail fades by Bayer density proportional to signal strength
               (shape tiers kept, hard on/off fill replaced by dither). */
            int lvl = sig * 16 / RD_TAIL;
            if (sig >= 11) {
                for (int yy = RD_WIRE_Y - 2; yy <= RD_WIRE_Y + 2; yy++) {
                    for (int xx = x0; xx < x0 + 3; xx++) kmo_dither_px(c, xx, yy, lvl);
                }
                kmo_dither_px(c, x0 + 1, RD_WIRE_Y - 3, lvl);
            } else if (sig >= 6) {
                for (int yy = RD_WIRE_Y - 1; yy <= RD_WIRE_Y + 1; yy++) {
                    for (int xx = x0; xx < x0 + 3; xx++) kmo_dither_px(c, xx, yy, lvl);
                }
            } else {
                kmo_dither_hline(c, x0, RD_WIRE_Y, 3, lvl);
            }
        }
        /* Ignition spark: fresh segments (sig near max) pop a pixel 2px above
         * with ease-out-back — a brief overshoot that sells the signal arriving.
         * The spark fades in through the Bayer matrix. */
        if (sig >= RD_TAIL - 2) {
            uint32_t age = (uint32_t)(RD_TAIL - sig);
            int pop = kmo_ease_out_back((2u - age) * 200u, 400u);
            int slvl = pop * 16 / 1000;
            if (slvl > 16) slvl = 16;
            kmo_dither_px(c, x0 + 1, RD_WIRE_Y - 5, slvl);
        }
    }

    rd_top_band(c, "REDSTONE");
    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 116, "WPM", true);
    rd_draw_u32(c, 26, 116, s->wpm);
}

static void rd_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t front = rd_front_px(s);
    uint32_t p = front % RD_CYCLE;

    kso_hline(c, 2, RD_RP_Y, 60, true);

    /* Wire pulse head rides just above the line, rippling ±1px on a sine. */
    if (p < RD_SPAN) {
        int bob = kso_sin32((s->now_ms / 50u) & 31u) / 127;
        kso_px(c, RD_X0 + (int)p, RD_RP_Y - 1 + bob, true);
    }

    for (int i = 0; i < RD_RP_N; i++) {
        int cx = RD_X0 + i * 14;
        /* Stage i sees the pulse i*6 px later: the added repeater delay. */
        int sig = rd_signal(front - (uint32_t)(i * 6u), i * 14);
        kso_rect(c, cx - 5, RD_RP_Y - 12, 10, 12, true);
        kso_rect(c, cx - 3, RD_RP_Y - 9, 6, 6, true);
        kso_px(c, cx, RD_RP_Y - 6, true);
        if (sig > 0) {
            /* Lamp brightness fades by Bayer density with signal strength. */
            int lvl = sig * 16 / RD_TAIL;
            if (sig >= 8) {
                for (int yy = RD_RP_Y - 18; yy <= RD_RP_Y - 16; yy++) {
                    for (int xx = cx - 1; xx <= cx + 1; xx++) kmo_dither_px(c, xx, yy, lvl);
                }
                kmo_dither_px(c, cx, RD_RP_Y - 19, lvl);
                /* Ignition spark: fresh lamps pop a pixel 2px above
                 * (ease-out-back), fading in through the Bayer matrix. */
                if (sig >= RD_TAIL - 2) {
                    uint32_t age = (uint32_t)(RD_TAIL - sig);
                    int pop = kmo_ease_out_back((2u - age) * 200u, 400u);
                    int slvl = pop * 16 / 1000;
                    if (slvl > 16) slvl = 16;
                    kmo_dither_px(c, cx, RD_RP_Y - 21, slvl);
                }
            } else if (sig >= 4) {
                kmo_dither_hline(c, cx - 1, RD_RP_Y - 17, 3, lvl);
            } else {
                kmo_dither_px(c, cx, RD_RP_Y - 17, lvl);
            }
        }
        kso_draw_text_centered(c, cx, RD_RP_Y + 6, RD_TICKS[i], true);
    }

    rd_top_band(c, "REPEATER");
    kso_fill_rect(c, 0, 112, 64, 16, false);
    kso_hline(c, 0, 112, 64, true);
    kso_draw_text(c, 2, 116, "DELAY 8T", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) rd_left(c, s);
    else rd_right(c, s);
}
