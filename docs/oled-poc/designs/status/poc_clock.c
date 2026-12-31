// Animation: balanced
/*
 * PoC — "Clock" (OLED 64x128, Sofle Choc Pro).
 *
 * Status/telemetry clock. The kso_state_t ABI exposes only now_ms (ms since
 * boot), so both faces derive HH:MM:SS and a "DAY n" counter from it; on real
 * firmware now_ms can be the RTC epoch and the date becomes a calendar date.
 *
 * Balanced mode (not events): the hands must advance while the keyboard is
 * idle, and balanced still throttles to 2 fps after 10 s idle — enough to tick
 * the second hand while saving power. Events mode would freeze the clock.
 *
 * Sub-second motion on both halves (so frames 300 ms apart always differ):
 * the analog second hand sweeps smoothly from a millisecond phase with a rim
 * dot riding it, the digital colons blink at a 500 ms period, and a scan
 * tick sweeps the right-half seconds bar once per second.
 *
 * Left:  analog clock face — 2 px ring, 12 hour ticks, hour/minute/second
 *        hands from the 32-step integer sine table, digital HH:MM:SS and day
 *        counter below, layer-name marquee at the bottom.
 * Right: big 2x-scaled digital HH:MM, seconds progress bar with scan tick,
 *        day counter, WPM gauge bar, per-half key counters, lock flags, last key.
 */
#include "oled_canvas.h"

/* Right-aligned decimal, no stdio. */
static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, right - 5, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, right - kso_text_width(buf + i), y, buf + i, true);
}

/* buf >= 9 bytes: "HH:MM:SS", hours mod 100 (uptime-friendly). */
static void fmt_hms(char *buf, uint32_t now_ms) {
    uint32_t t = now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 100u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);
    buf[0] = (char)('0' + hh / 10u);
    buf[1] = (char)('0' + hh % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + mm / 10u);
    buf[4] = (char)('0' + mm % 10u);
    buf[5] = ':';
    buf[6] = (char)('0' + ss / 10u);
    buf[7] = (char)('0' + ss % 10u);
    buf[8] = '\0';
}

/* buf >= 8 bytes: "DAY 003" — days since boot (mod 1000). */
static void fmt_day(char *buf, uint32_t now_ms) {
    uint32_t d = (now_ms / 86400000u) % 1000u;
    buf[0] = 'D'; buf[1] = 'A'; buf[2] = 'Y'; buf[3] = ' ';
    buf[4] = (char)('0' + d / 100u);
    buf[5] = (char)('0' + (d / 10u) % 10u);
    buf[6] = (char)('0' + d % 10u);
    buf[7] = '\0';
}

/* 2x-scaled 5x7 text (each font pixel becomes a 2x2 block). */
static void draw_text_2x(kso_canvas_t *c, int x, int y, const char *t) {
    for (; *t; t++, x += 12) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)*t - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = g[col];
            for (int row = 0; row < 7; row++) {
                if (bits & (uint8_t)(1u << row)) {
                    kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
                }
            }
        }
    }
}

static int text_2x_width(const char *t) {
    size_t n = strlen(t);
    return n == 0 ? 0 : (int)(n * 12u - 2u);
}

/* Clock hand from center; phase in 1/32-turn units, 0 = 12 o'clock, clockwise. */
static void hand(kso_canvas_t *c, int cx, int cy, uint32_t phase, int len, int thick) {
    int ex = cx + (len * kso_sin32(phase)) / 127;
    int ey = cy - (len * kso_sin32(phase + 8u)) / 127; /* sin(p+8) == cos(p) */
    for (int o = 0; o < thick; o++) kso_line(c, cx + o, cy, ex + o, ey, true);
}

static void clock_face(kso_canvas_t *c, int cx, int cy, int r, uint32_t now_ms) {
    uint32_t t = now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 24u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);

    kso_fill_circle(c, cx, cy, r, true);
    kso_fill_circle(c, cx, cy, r - 2, false); /* 2 px ring */

    for (unsigned h = 0; h < 12u; h++) { /* hour ticks, longer at quarters */
        uint32_t ph = (h * 32u) / 12u;
        int ro = r - 3;
        int ri = (h % 3u == 0u) ? r - 8 : r - 5;
        int xo = cx + (ro * kso_sin32(ph)) / 127;
        int yo = cy - (ro * kso_sin32(ph + 8u)) / 127;
        int xi = cx + (ri * kso_sin32(ph)) / 127;
        int yi = cy - (ri * kso_sin32(ph + 8u)) / 127;
        kso_line(c, xi, yi, xo, yo, true);
    }

    uint32_t hp = (((hh % 12u) * 1920u) + mm * 32u) / 720u;  /* hour   */
    uint32_t mp = (mm * 1920u + ss * 32u) / 3600u;           /* minute */
    uint32_t sp = (now_ms / 40u) % 32u;   /* second hand sweeps smoothly, ms phase */
    hand(c, cx, cy, hp, r - 14, 3);
    hand(c, cx, cy, mp, r - 7, 2);
    hand(c, cx, cy, sp, r - 4, 1);
    /* second-hand tail, opposite direction */
    int tx = cx - (5 * kso_sin32(sp)) / 127;
    int ty = cy + (5 * kso_sin32(sp + 8u)) / 127;
    kso_line(c, cx, cy, tx, ty, true);
    /* rim dot riding the second-hand phase */
    int rx = cx + ((r - 2) * kso_sin32(sp)) / 127;
    int ry = cy - ((r - 2) * kso_sin32(sp + 8u)) / 127;
    kso_fill_circle(c, rx, ry, 1, true);
    kso_fill_circle(c, cx, cy, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    char buf[9];
    kso_draw_text_centered(c, 32, 2, "ANALOG", true);
    clock_face(c, 32, 46, 27, s->now_ms);
    fmt_hms(buf, s->now_ms);
    if (((s->now_ms / 500u) & 1u) != 0u) {   /* colons blink at 500 ms */
        buf[2] = ' ';
        buf[5] = ' ';
    }
    kso_draw_text_centered(c, 32, 80, buf, true);
    kso_hline(c, 4, 92, 56, true);
    fmt_day(buf, s->now_ms);
    kso_draw_text_centered(c, 32, 98, buf, true);
    kso_hline(c, 4, 110, 56, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 116, lname, s->now_ms, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[9];
    uint32_t t = s->now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 24u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);

    kso_draw_text_centered(c, 32, 2, "DIGITAL", true);

    /* big 2x HH:MM */
    buf[0] = (char)('0' + hh / 10u);
    buf[1] = (char)('0' + hh % 10u);
    buf[2] = (((s->now_ms / 500u) & 1u) == 0u) ? ':' : ' ';  /* blinking colon */
    buf[3] = (char)('0' + mm / 10u);
    buf[4] = (char)('0' + mm % 10u);
    buf[5] = '\0';
    draw_text_2x(c, 32 - text_2x_width(buf) / 2, 12, buf);

    /* millisecond sweep line above the bar: fills once per second */
    for (int i = 0; i < 56; i += 2) kso_px(c, 4 + i, 28, true);
    int msf = (int)(((s->now_ms % 1000u) * 56u) / 1000u);
    if (msf > 0) kso_hline(c, 4, 28, msf, true);

    /* seconds progress bar + a scan tick that sweeps it once per second */
    kso_rect(c, 3, 30, 58, 9, true);
    int sf = (int)((56u * ss) / 60u);
    if (sf > 0) kso_fill_rect(c, 4, 31, sf, 7, true);
    int sx = 4 + (int)(((s->now_ms % 1000u) * 56u) / 1000u);
    kso_vline(c, sx, 30, 9, true);

    fmt_day(buf, s->now_ms);
    kso_draw_text_centered(c, 32, 46, buf, true);

    kso_hline(c, 4, 58, 56, true);

    /* WPM gauge bar (linear variant, 0..120 wpm full scale) */
    kso_draw_text(c, 2, 64, "WPM", true);
    draw_u32_right(c, 62, 64, s->wpm);
    kso_rect(c, 2, 74, 60, 9, true);
    int wpm = s->wpm > 120u ? 120 : (int)s->wpm;
    int wf = (58 * wpm) / 120;
    if (wf > 0) kso_fill_rect(c, 3, 75, wf, 7, true);

    kso_hline(c, 4, 90, 56, true);

    /* per-half key counters */
    kso_draw_text(c, 2, 98, "L", true);
    draw_u32_right(c, 30, 98, s->left_presses);
    kso_draw_text(c, 34, 98, "R", true);
    draw_u32_right(c, 62, 98, s->right_presses);

    /* lock flags */
    if (s->locks == 0u) {
        kso_draw_text(c, 2, 112, "NO LOCKS", true);
    } else {
        int x = 2;
        if (s->locks & KSO_LOCK_CAPS) { kso_draw_text(c, x, 112, "CAPS", true); x += 26; }
        if (s->locks & KSO_LOCK_NUM) { kso_draw_text(c, x, 112, "NUM", true); x += 22; }
        if (s->locks & KSO_LOCK_SCROLL) { kso_draw_text(c, x, 112, "SCR", true); x += 22; }
        if (s->locks & KSO_LOCK_CAPS_WORD) { kso_draw_text(c, x, 112, "CW", true); }
    }

    if (s->last_key[0]) {
        kso_draw_marquee_centered(c, 0, 64, 120, s->last_key, s->now_ms, true);
    } else {
        kso_draw_text_centered(c, 32, 120, "READY", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
