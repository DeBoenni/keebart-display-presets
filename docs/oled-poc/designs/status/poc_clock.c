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
 * dot riding it, the digital colons breathe through a Bayer-dithered fade,
 * and a scan tick sweeps the right-half seconds bar once per second.
 *
 * Left:  analog clock face — 2 px ring, 12 hour ticks, hour/minute/second
 *        hands from the 32-step integer sine table, digital HH:MM:SS and day
 *        counter below, layer-name marquee at the bottom.
 * Right: big 2x-scaled digital HH:MM, seconds progress bar with scan tick,
 *        day counter, WPM gauge bar, per-half key counters, lock flags, last key.
 *
 * Motion: ease-out family for every discrete transition; linear phase is
 *         reserved for the continuous loops (second-hand sweep, scan tick,
 *         marquee), which the spec permits for loops only.
 *         Hero:    the seconds bar — each rollover eases the fill from the
 *                  previous second's width to the new one over 200 ms
 *                  (ease-out), so the bar ticks instead of jumping.
 *         Support: the digital colons breathe via a 4x4 Bayer dither fade
 *                  (200 ms ramps, 1000 ms period) instead of a binary blink;
 *                  the WPM bar eases toward its target over 300 ms; lock
 *                  flags fade in on a 100 ms stagger (400 ms total) when the
 *                  lock state changes.
 *         Texture: the analog second hand + rim dot sweep (continuous loop).
 *         Anticipation: on each minute rollover the big HH:MM dips 1 px for
 *                  100 ms, then slides up 2 px into place over 200 ms.
 *         Follow-through: the eased seconds fill lands 200 ms after the
 *                  rollover, after the scan tick has already passed.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define CLK_COLON_PERIOD 1000u
#define CLK_COLON_RAMP   200u
#define CLK_BAR_EASE_MS  200u
#define CLK_WPM_MS       300u
#define CLK_MIN_ANTIC_MS 100u
#define CLK_MIN_SLIDE_MS 200u
#define CLK_LOCK_STAGGER 100u
#define CLK_LOCK_FADE_MS 200u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

/* Generic eased value track: 100 ms anticipation counter-move, then an
 * ease-out approach to the target over dur_ms. */
typedef struct {
    int from;
    int target;
    int shown;
    uint32_t ms;
    uint8_t primed;
} ease_track_t;

static int ease_track(ease_track_t *tr, int target, uint32_t now_ms, uint32_t dur_ms) {
    if (tr->primed == 0u || tr->target != target) {
        tr->from = tr->primed ? tr->shown : target;
        tr->target = target;
        tr->ms = now_ms;
        tr->primed = 1u;
    }
    uint32_t age = now_ms - tr->ms;
    int dir = (target > tr->from) ? 1 : (target < tr->from ? -1 : 0);
    int start = tr->from - dir;
    int shown;
    if (age < 100u) {
        shown = start;
    } else {
        uint32_t t = age - 100u;
        if (t > dur_ms) t = dur_ms;
        int p = ease_out((int)(t * 256u / dur_ms));
        shown = start + (target - start) * p / 256;
    }
    if (shown < 0) shown = 0;
    tr->shown = shown;
    return shown;
}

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

/* Colon blink level: 200 ms Bayer ramps around a 1000 ms period, so the
 * colons breathe instead of binary-blinking. */
static int colon_level(uint32_t now_ms) {
    uint32_t ph = now_ms % CLK_COLON_PERIOD;
    if (ph < CLK_COLON_RAMP) return (int)(ph * 16u / CLK_COLON_RAMP);
    if (ph < 500u) return 16;
    if (ph < 500u + CLK_COLON_RAMP) {
        return 16 - (int)((ph - 500u) * 16u / CLK_COLON_RAMP);
    }
    return 0;
}

/* Punch the ':' glyph pixels (font columns 1-2, rows 1,2,4,5) through the
 * Bayer fade: pixels failing the dither test are erased, so the colon
 * dissolves and re-forms instead of switching. scale = 1 or 2. */
static void colon_blink(kso_canvas_t *c, int x, int y, int scale, int level) {
    static const uint8_t ROWS[4] = { 1u, 2u, 4u, 5u };
    for (int col = 1; col <= 2; col++) {
        for (int r = 0; r < 4; r++) {
            for (int dx = 0; dx < scale; dx++) {
                for (int dy = 0; dy < scale; dy++) {
                    int px = x + col * scale + dx;
                    int py = y + (int)ROWS[r] * scale + dy;
                    if (!fade_hit(px, py, level)) kso_px(c, px, py, false);
                }
            }
        }
    }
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
    uint32_t mp = (mm * 1920u + (now_ms / 1000u) % 60u * 32u) / 3600u; /* minute */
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
    int tx = 32 - kso_text_width(buf) / 2;
    kso_draw_text(c, tx, 80, buf, true);
    /* Bayer-dithered colon breathe (replaces the binary 500 ms blink). */
    int level = colon_level(s->now_ms);
    colon_blink(c, tx + 2 * 6, 80, 1, level);
    colon_blink(c, tx + 5 * 6, 80, 1, level);
    kso_hline(c, 4, 92, 56, true);
    fmt_day(buf, s->now_ms);
    kso_draw_text_centered(c, 32, 98, buf, true);
    kso_hline(c, 4, 110, 56, true);
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, 64, 116, lname, s->now_ms, true);
}

/* Minute-rollover clock for the big digits' anticipation dip + slide. */
static struct {
    uint32_t minute;
    uint32_t ms;
    uint8_t primed;
} mintrk;

/* Lock-change clock for the staggered flag fade-in. */
static struct {
    uint8_t locks;
    uint8_t base;
    uint32_t ms;
    uint8_t primed;
} lck;

static ease_track_t wpm_trk;

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char buf[9];
    uint32_t t = s->now_ms / 1000u;
    unsigned hh = (unsigned)((t / 3600u) % 24u);
    unsigned mm = (unsigned)((t / 60u) % 60u);
    unsigned ss = (unsigned)(t % 60u);

    kso_draw_text_centered(c, 32, 2, "DIGITAL", true);

    /* Big 2x HH:MM with a Bayer-breathing colon. Anticipation: on each
     * minute rollover the digits dip 1 px for 100 ms, then slide up 2 px
     * into place over 200 ms (ease-out). */
    uint32_t minute = s->now_ms / 60000u;
    if (mintrk.primed == 0u || mintrk.minute != minute) {
        mintrk.minute = minute;
        mintrk.ms = s->now_ms;
        mintrk.primed = 1u;
    }
    uint32_t mage = s->now_ms - mintrk.ms;
    int dy = 0;
    if (mage < CLK_MIN_ANTIC_MS) dy = 1;
    else if (mage < CLK_MIN_ANTIC_MS + CLK_MIN_SLIDE_MS) {
        int p = ease_out((int)((mage - CLK_MIN_ANTIC_MS) * 256u / CLK_MIN_SLIDE_MS));
        dy = ((256 - p) * 2) / 256;
    }

    buf[0] = (char)('0' + hh / 10u);
    buf[1] = (char)('0' + hh % 10u);
    buf[2] = ':';
    buf[3] = (char)('0' + mm / 10u);
    buf[4] = (char)('0' + mm % 10u);
    buf[5] = '\0';
    int bx = 32 - text_2x_width(buf) / 2;
    draw_text_2x(c, bx, 12 + dy, buf);
    colon_blink(c, bx + 2 * 12, 12 + dy, 2, colon_level(s->now_ms));

    /* millisecond sweep line above the bar: fills once per second */
    for (int i = 0; i < 56; i += 2) kso_px(c, 4 + i, 28, true);
    int msf = (int)(((s->now_ms % 1000u) * 56u) / 1000u);
    if (msf > 0) kso_hline(c, 4, 28, msf, true);

    /* Seconds progress bar: the fill eases from the previous second's width
     * to the new one over 200 ms (hero tick) instead of jumping. */
    kso_rect(c, 3, 30, 58, 9, true);
    int cur = (int)((56u * ss) / 60u);
    int prev = (int)((56u * ((ss + 59u) % 60u)) / 60u);
    uint32_t sph = s->now_ms % 1000u;
    int sf;
    if (sph < CLK_BAR_EASE_MS) {
        int p = ease_out((int)(sph * 256u / CLK_BAR_EASE_MS));
        sf = prev + (cur - prev) * p / 256;
    } else {
        sf = cur;
    }
    if (sf > 0) kso_fill_rect(c, 4, 31, sf, 7, true);
    /* scan tick sweeps the bar once per second (continuous loop: linear OK) */
    int sx = 4 + (int)(((s->now_ms % 1000u) * 56u) / 1000u);
    kso_vline(c, sx, 30, 9, true);

    fmt_day(buf, s->now_ms);
    kso_draw_text_centered(c, 32, 46, buf, true);

    kso_hline(c, 4, 58, 56, true);

    /* WPM gauge bar (0..120 wpm full scale), eased toward its target. */
    kso_draw_text(c, 2, 64, "WPM", true);
    draw_u32_right(c, 62, 64, s->wpm);
    kso_rect(c, 2, 74, 60, 9, true);
    int wpm = s->wpm > 120u ? 120 : (int)s->wpm;
    int wf = ease_track(&wpm_trk, (58 * wpm) / 120, s->now_ms, CLK_WPM_MS);
    if (wf > 0) kso_fill_rect(c, 3, 75, wf, 7, true);

    kso_hline(c, 4, 90, 56, true);

    /* per-half key counters */
    kso_draw_text(c, 2, 98, "L", true);
    draw_u32_right(c, 30, 98, s->left_presses);
    kso_draw_text(c, 34, 98, "R", true);
    draw_u32_right(c, 62, 98, s->right_presses);

    /* Lock flags: newly-set flags Bayer-fade in on a 100 ms stagger
     * (400 ms total, under the 500 ms cap). */
    if (lck.primed == 0u || lck.locks != s->locks) {
        lck.base = lck.primed ? lck.locks : s->locks;
        lck.locks = s->locks;
        lck.ms = s->now_ms;
        lck.primed = 1u;
    }
    uint32_t lage = s->now_ms - lck.ms;
    if (s->locks == 0u) {
        kso_draw_text(c, 2, 112, "NO LOCKS", true);
    } else {
        static const char *const NAMES[4] = { "CAPS", "NUM", "SCR", "CW" };
        static const uint8_t BITS[4] = {
            KSO_LOCK_CAPS, KSO_LOCK_NUM, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
        };
        static const int ADV[4] = { 26, 22, 22, 0 };
        int x = 2;
        for (int i = 0; i < 4; i++) {
            if ((s->locks & BITS[i]) == 0u) continue;
            bool is_new = (lck.base & BITS[i]) == 0u;
            if (is_new && lage < 500u) {
                uint32_t start = (uint32_t)i * CLK_LOCK_STAGGER;
                if (lage >= start) {
                    uint32_t lt = lage - start;
                    if (lt > CLK_LOCK_FADE_MS) lt = CLK_LOCK_FADE_MS;
                    int p = ease_out((int)(lt * 256u / CLK_LOCK_FADE_MS));
                    draw_text_fade(c, x, 112, NAMES[i], (p * 16) / 256);
                }
            } else {
                kso_draw_text(c, x, 112, NAMES[i], true);
            }
            x += ADV[i];
        }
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
