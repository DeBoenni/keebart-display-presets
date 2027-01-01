// Animation: balanced
/*
 * PoC 77 — "Pomodoro" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: a sweep hand and a comet on the ring track keep moving with
 * now_ms even when nobody types. The 25:00 work / 5:00 break cycle is pure
 * integer math on now_ms; the arc-filling loop follows the integer arc-sweep
 * idiom of TurtleAnimations legacy/golden_spirograph.py.
 *
 * Left:  phase ring with sweep hand, blinking mm:ss remaining, session rows.
 * Right: WORK/BREAK at 2x, remaining time, phase progress bar, cycle info.
 *
 * Motion: easing family = ease-out for the phase-transition crossfade; the
 *         sweep hand, comet and hatch slide are continuous loops and stay
 *         linear per spec. HERO = phase ring + headline crossfade;
 *         SUPPORT = head bead; TEXTURE = sweep hand and comet. Anticipation:
 *         the head bead pulls inward 1 px during the 100 ms before each
 *         phase boundary. Follow-through: the WORK/BREAK headline crossfades
 *         through 4x4 Bayer dither over 400 ms (ease-out ramp) instead of
 *         snapping. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the phase-transition crossfade; headlines fade via 4x4
 * Bayer ordered dithering. Continuous loops (sweep hand, comet) stay linear
 * per spec. All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

static bool g_prev_brk;        /* phase at the previous frame */
static uint32_t g_trans_ms;    /* when the WORK/BREAK transition last happened */
static bool g_trans_primed;

#define WORK_S 1500u                 /* 25:00 focus */
#define BREAK_S 300u                 /* 5:00 break */
#define CYCLE_S (WORK_S + BREAK_S)   /* 30:00 full cycle, from now_ms */
#define SEG 64                       /* arc slots per turn */
#define CX 32
#define CY 58
#define R_OUT 27
#define R_IN 21

/* Sine for one of 64 slots, interpolated from the 32-step table. */
static int sin64(uint32_t slot) {
    int a = kso_sin32(slot >> 1);
    int b = kso_sin32((slot >> 1) + 1u);
    return a + ((b - a) * (int)(slot & 1u)) / 2;
}

/* Point on the ring at slot k, counting clockwise from twelve o'clock. */
static void ring_point(int k, int r, int *out_x, int *out_y) {
    uint32_t a = (80u - (uint32_t)k) & 63u;   /* slot 0 sits at the top */
    int si = sin64(a);
    int co = sin64((a + 16u) & 63u);
    *out_x = CX + co * r / 127;
    *out_y = CY - si * r / 127;
}

/* Decimal text for v without leading zeros; returns the length. */
static int fmt_u32(char *buf, uint32_t v) {
    char rev[10];
    int n = 0;
    do {
        rev[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10);
    for (int i = 0; i < n; i++) buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return n;
}

/* mm:ss for a second count, always two digits per field. */
static void fmt_mmss(char *buf, uint32_t sec) {
    uint32_t mm = sec / 60u;
    uint32_t ss = sec % 60u;
    buf[0] = (char)('0' + (mm / 10u) % 10u);
    buf[1] = (char)('0' + mm % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + (ss / 10u) % 10u);
    buf[4] = (char)('0' + ss % 10u);
    buf[5] = '\0';
}

/* One 5x7 glyph at 2x: ten pixels wide, fourteen tall. */
static void big_glyph(kso_canvas_t *c, int x, int y, char ch) {
    unsigned u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (cols[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

/* 2x text centered on cx; the 2x width is exactly 2 * kso_text_width(text). */
static void big_text(kso_canvas_t *c, int cx, int y, const char *text) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) big_glyph(c, x + i * 12, y, text[i]);
}

/* 5x7 text centered on cx, drawn through Bayer dither at the given opacity
 * (0..16): used for the phase-title crossfade at WORK/BREAK transitions. */
static void text_d(kso_canvas_t *c, int cx, int y, const char *text, int opacity) {
    int x = cx - kso_text_width(text) / 2;
    for (int i = 0; text[i] != '\0'; i++) {
        unsigned u = (unsigned char)text[i];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((cols[col] & (uint8_t)(1u << row)) &&
                    dither_on(x + i * 6 + col, y + row, opacity)) {
                    kso_px(c, x + i * 6 + col, y + row, true);
                }
            }
        }
    }
}

/* 2x text centered on cx through Bayer dither (see text_d). */
static void big_text_d(kso_canvas_t *c, int cx, int y, const char *text, int opacity) {
    int x = cx - kso_text_width(text);
    for (int i = 0; text[i] != '\0'; i++) {
        unsigned u = (unsigned char)text[i];
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if (cols[col] & (uint8_t)(1u << row)) {
                    for (int sy = 0; sy < 2; sy++) {
                        for (int sx = 0; sx < 2; sx++) {
                            int px = x + i * 12 + col * 2 + sx;
                            int py = y + row * 2 + sy;
                            if (dither_on(px, py, opacity)) kso_px(c, px, py, true);
                        }
                    }
                }
            }
        }
    }
}

/* Opacity 0..16 for the incoming phase headline during the 400 ms crossfade
 * after a WORK/BREAK transition; ease-out ramp, settling at full density. */
static int trans_opacity(const kso_state_t *s) {
    uint32_t el = s->now_ms - g_trans_ms;
    if (el >= 400u) return 16;
    return 4 + ease_out((int)(el * 256u / 400u)) * 12 / 256;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 1000u;
    uint32_t phase = t % CYCLE_S;
    bool brk = phase >= WORK_S;
    uint32_t elapsed = brk ? phase - WORK_S : phase;
    uint32_t plen = brk ? BREAK_S : WORK_S;      /* constant, never zero */
    uint32_t remaining = plen - elapsed;

    int title_op = trans_opacity(s);
    if (title_op >= 16) kso_draw_text_centered(c, 32, 2, brk ? "BREAK" : "FOCUS", true);
    else text_d(c, 32, 2, brk ? "BREAK" : "FOCUS", title_op);
    kso_hline(c, 2, 11, 60, true);

    /* ring arc: filled beads for the elapsed part, dotted rim + comet for the rest */
    int filled = (int)((elapsed * (uint32_t)SEG) / plen);
    int head = (int)((s->now_ms / 70u) & 63u);
    for (int k = 0; k < SEG; k++) {
        int x, y, xi, yi;
        if (k < filled) {
            ring_point(k, (R_IN + R_OUT) / 2, &x, &y);
            kso_fill_circle(c, x, y, (R_OUT - R_IN) / 2, true);
            continue;
        }
        ring_point(k, R_OUT, &x, &y);
        ring_point(k, R_OUT - 1, &xi, &yi);
        kso_line(c, xi, yi, x, y, true);
        int back = (head - k) & 63;
        if (back < 5) {
            ring_point(k, R_OUT - 2 - (4 - back), &xi, &yi);
            kso_line(c, xi, yi, x, y, true);
        }
    }
    if (filled > 0) {
        int x, y;
        /* Anticipation: in the 100 ms before the phase boundary the head
         * bead pulls inward, telegraphing the WORK/BREAK transition. */
        uint32_t cyc_ms = s->now_ms % (CYCLE_S * 1000u);
        uint32_t b1 = WORK_S * 1000u;
        uint32_t d1 = cyc_ms > b1 ? cyc_ms - b1 : b1 - cyc_ms;
        uint32_t d2 = cyc_ms < CYCLE_S * 1000u - cyc_ms
                    ? cyc_ms : CYCLE_S * 1000u - cyc_ms;
        uint32_t dmin = d1 < d2 ? d1 : d2;
        ring_point(filled - 1, dmin < 100u ? R_OUT - 2 : R_OUT, &x, &y);
        kso_fill_circle(c, x, y, 2, true);
    }

    /* sweep hand: one ring turn per 1024 ms */
    int hs = (int)((s->now_ms / 16u) & 63u);
    int hx, hy;
    ring_point(hs, R_IN - 5, &hx, &hy);
    kso_line(c, CX, CY, hx, hy, true);
    kso_fill_circle(c, hx, hy, 1, true);

    /* mm:ss remaining inside the ring, colon blinking at 2 Hz */
    char tbuf[6];
    fmt_mmss(tbuf, remaining);
    tbuf[2] = ((s->now_ms / 500u) & 1u) ? ':' : ' ';
    kso_draw_text_centered(c, 32, CY - 3, tbuf, true);

    kso_hline(c, 2, 92, 60, true);
    char num[12];
    kso_draw_text(c, 3, 98, "SESS", true);
    int n = fmt_u32(num, t / CYCLE_S);
    kso_draw_text(c, 61 - kso_text_width(num), 98, num, true);

    kso_draw_text(c, 3, 110, brk ? "BRK 5:00" : "WRK 25:00", true);
    uint32_t pct = (elapsed * 100u) / plen;
    n = fmt_u32(num, pct);
    char pbuf[8];
    for (int i = 0; i < n; i++) pbuf[i] = num[i];
    pbuf[n] = '%';
    pbuf[n + 1] = '\0';
    kso_draw_text(c, 61 - kso_text_width(pbuf), 110, pbuf, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t t = s->now_ms / 1000u;
    uint32_t phase = t % CYCLE_S;
    bool brk = phase >= WORK_S;
    uint32_t elapsed = brk ? phase - WORK_S : phase;
    uint32_t plen = brk ? BREAK_S : WORK_S;
    uint32_t remaining = plen - elapsed;

    kso_draw_text_centered(c, 32, 2, "TIMER", true);
    /* Headline crossfades through Bayer dither over 400 ms after each
     * WORK/BREAK transition instead of snapping. */
    int head_op = trans_opacity(s);
    if (head_op >= 16) big_text(c, 32, 14, brk ? "BREAK" : "WORK");
    else big_text_d(c, 32, 14, brk ? "BREAK" : "WORK", head_op);
    kso_hline(c, 2, 32, 60, true);

    char tbuf[6];
    fmt_mmss(tbuf, remaining);
    kso_draw_text(c, 3, 40, "LEFT", true);
    kso_draw_text(c, 61 - kso_text_width(tbuf), 40, tbuf, true);

    char num[12];
    kso_draw_text(c, 3, 52, "SESS", true);
    fmt_u32(num, t / CYCLE_S);
    kso_draw_text(c, 61 - kso_text_width(num), 52, num, true);

    const char *ph = brk ? "BREAK" : "WORK";
    kso_draw_text(c, 3, 64, "PHASE", true);
    kso_draw_text(c, 61 - kso_text_width(ph), 64, ph, true);

    /* phase progress bar; the hatch slides across the unfilled part */
    kso_rect(c, 2, 78, 60, 8, true);
    int done = (int)((elapsed * 56u) / plen);
    if (elapsed != 0u && done == 0) done = 1;
    kso_fill_rect(c, 3, 79, done, 6, true);
    for (int i = done; i < 56; i++) {
        if (((uint32_t)i + s->now_ms / 40u) % 4u < 2u) kso_vline(c, 3 + i, 79, 6, true);
    }

    /* blinking phase dot */
    if ((s->now_ms / 500u) & 1u) {
        kso_fill_circle(c, 7, 100, 3, true);
    } else {
        kso_px(c, 4, 100, true);
        kso_px(c, 10, 100, true);
        kso_px(c, 7, 97, true);
        kso_px(c, 7, 103, true);
    }
    kso_draw_text(c, 15, 97, brk ? "CHILL" : "FOCUS", true);

    kso_draw_text_centered(c, 32, 110, "25:00 + 5:00", true);
    kso_draw_text_centered(c, 32, 120, "CYCLE 30:00", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    /* Track WORK->BREAK phase changes so the headlines can crossfade through
     * Bayer dither over 400 ms instead of snapping. */
    uint32_t t = s->now_ms / 1000u;
    bool brk = (t % CYCLE_S) >= WORK_S;
    if (!g_trans_primed) {
        g_trans_primed = true;
        g_prev_brk = brk;
        g_trans_ms = s->now_ms;
    } else if (brk != g_prev_brk) {
        g_prev_brk = brk;
        g_trans_ms = s->now_ms;
    }
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
