// Animation: balanced
/*
 * PoC 930 — "Split Link Packets" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and sleep
 * after 60 s. Every frame is derived from the state snapshot and now_ms; the
 * only retained state is the recency-bar and pill transition clocks. Recent
 * typing sends 2x2 packets over a dotted two-lane cable. WPM tightens packet
 * spacing, and the larger L/R press counter selects the busier direction
 * (ties favor L->R).
 *
 * Left:  inner-edge plug with upper-lane packets leaving toward the right
 *        screen edge and lower-lane packets arriving, L counter, link status,
 *        and a small activity antenna with a blinking dot.
 * Right: inner-edge plug with upper-lane packets arriving from the left
 *        screen edge and lower-lane packets leaving, R counter, recency bars,
 *        and WPM.
 *
 * Motion: linear phase is reserved for the continuous packet travel and
 *         antenna loops (per spec); ease-out shapes every discrete beat.
 *         Hero:    the recency bars — on each press the lit bars grow upward
 *                  on an ease-out over 200 ms, staggered 100 ms (400 ms
 *                  total); as recency decays, each bar that turns off Bayer-
 *                  fades out over 200 ms (follow-through).
 *         Support: packets Bayer-fade in/out at the lane edges (spawn and
 *                  despawn dither instead of popping); the ACTIVE/IDLE pill
 *                  Bayer-crossfades over 200 ms at the recency boundary; the
 *                  antenna dot breathes through a Bayer ramp instead of a
 *                  binary blink.
 *         Texture: the packet travel itself (continuous loop).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define LINK_TRACE_LEN 20
#define LINK_LEFT_TRACE_X 44
#define LINK_RIGHT_TRACE_X 0
#define LINK_UPPER_Y 32
#define LINK_LOWER_Y 48
#define LINK_RECENT_MS 2000u
#define LINK_RECENCY_STEP_MS 500u
#define LINK_RECENCY_BARS 8

#define LK_GROW_MS    200u
#define LK_STAGGER_MS 100u
#define LK_FADE_MS    200u
#define LK_PILL_MS    200u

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

/* Deterministic per-packet phase offset; no mutable random state. */
static uint32_t packet_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* Unsigned subtraction keeps recency correct across the uint32_t wrap. */
static uint32_t press_age_ms(const kso_state_t *s) {
    if (s->last_press_ms == 0u) return UINT32_MAX;
    return s->now_ms - s->last_press_ms;
}

static bool typing_recent(const kso_state_t *s, uint32_t age_ms) {
    return s->last_press_ms != 0u && age_ms < LINK_RECENT_MS;
}

/* Higher WPM means shorter spacing; the busier lane also moves faster.
 * Travel divisors are quantized to 100 ms per the motion spec. */
static uint32_t packet_spacing(uint8_t wpm, bool busy) {
    uint32_t spacing = 24u - ((uint32_t)wpm * 16u) / 255u;
    if (!busy) spacing += 8u;
    return spacing;
}

/* 2x2 packet gated through the Bayer dither so it can fade at the edges. */
static void pk_packet(kso_canvas_t *c, int x, int y, int level) {
    for (int dy = 0; dy < 2; dy++) {
        for (int dx = 0; dx < 2; dx++) {
            if (fade_hit(x + dx, y + dy, level)) kso_px(c, x + dx, y + dy, true);
        }
    }
}

/* Lane 0 travels L->R; lane 1 travels R->L. Both halves share the phase.
 * Packets Bayer-fade in at the spawn edge and out at the despawn edge. */
static void draw_packet_lane(kso_canvas_t *c, const kso_state_t *s,
                             int trace_x, int lane, bool busy) {
    uint32_t spacing = packet_spacing(s->wpm, busy);
    uint32_t count = ((uint32_t)LINK_TRACE_LEN + spacing - 1u) / spacing;
    uint32_t travel = s->now_ms / (busy ? 100u : 200u);
    if (count > 4u) count = 4u;

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t hash = packet_hash((uint32_t)lane * 19u + i * 7u);
        uint32_t offset = i * spacing + (hash & 3u);
        uint32_t pos = (travel + offset) % (uint32_t)LINK_TRACE_LEN;
        int x = trace_x + (lane == 0 ? (int)pos
                                    : (int)((uint32_t)LINK_TRACE_LEN - 1u - pos));
        int y = (lane == 0 ? LINK_UPPER_Y : LINK_LOWER_Y) - 1;
        /* edge fade: 4 px ramp at both ends of the trace */
        uint32_t edge = pos < 4u ? pos + 1u
                      : (pos > (uint32_t)LINK_TRACE_LEN - 5u
                         ? (uint32_t)LINK_TRACE_LEN - pos : 4u);
        int level = (int)(edge * 16u / 4u);
        if (level > 16) level = 16;
        pk_packet(c, x, y, level);
    }
}

static void draw_trace(kso_canvas_t *c, const kso_state_t *s, int trace_x,
                       bool recent, bool left_busy) {
    for (int x = trace_x; x < trace_x + LINK_TRACE_LEN; x += 3) {
        kso_px(c, x, LINK_UPPER_Y, true);
        kso_px(c, x, LINK_LOWER_Y, true);
    }
    if (!recent) return;

    draw_packet_lane(c, s, trace_x, 0, left_busy);
    draw_packet_lane(c, s, trace_x, 1, !left_busy);
}

/* Rectangular plug body, two prong lines, and an inset top/bottom detail. */
static void draw_plug(kso_canvas_t *c, bool left_half) {
    int x = left_half ? 18 : 26;
    int prong_x0 = left_half ? 38 : 20;
    int prong_x1 = left_half ? 43 : 25;

    kso_rect(c, x, 24, 20, 32, true);
    kso_hline(c, x + 4, 28, 12, true);
    kso_hline(c, x + 4, 52, 12, true);
    kso_line(c, prong_x0, LINK_UPPER_Y, prong_x1, LINK_UPPER_Y, true);
    kso_line(c, prong_x0, LINK_LOWER_Y, prong_x1, LINK_LOWER_Y, true);
    kso_draw_text_centered(c, x + 10, 38, left_half ? "L" : "R", true);
}

static void draw_header(kso_canvas_t *c, bool left_busy) {
    kso_draw_text_centered(c, 32, 2, "SPLIT LINK", true);
    kso_hline(c, 2, 11, 60, true);
    kso_draw_text_centered(c, 32, 14, left_busy ? "L>>R BUSY" : "R>>L BUSY", true);
}

/* Unsigned decimal conversion with enough space for any uint32_t. */
static unsigned format_u32(char *buf, uint32_t v) {
    char rev[10];
    unsigned n = 0u;
    do {
        rev[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u && n < 10u);
    for (unsigned i = 0u; i < n; i++) buf[i] = rev[n - 1u - i];
    buf[n] = '\0';
    return n;
}

static void draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    format_u32(buf, v);
    kso_draw_text_centered(c, cx, y, buf, true);
}

static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    format_u32(buf, v);
    kso_draw_text(c, right - kso_text_width(buf) + 1, y, buf, true);
}

/* Antenna dot breathes through a Bayer ramp (200 ms ramps on a 1000 ms
 * period while recent, 2000 ms while idle) instead of a binary blink. */
static void draw_antenna(kso_canvas_t *c, const kso_state_t *s, bool recent) {
    uint32_t period = recent ? 1000u : 2000u;
    uint32_t ph = s->now_ms % period;
    int level;
    if (ph < 200u) level = (int)(ph * 16u / 200u);
    else if (ph < period / 2u) level = 16;
    else if (ph < period / 2u + 200u) level = 16 - (int)((ph - period / 2u) * 16u / 200u);
    else level = 0;

    kso_line(c, 8, 54, 8, 33, true);
    kso_px(c, 5, 51, true);
    kso_px(c, 11, 51, true);
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy <= 4 && fade_hit(8 + dx, 29 + dy, level)) {
                kso_px(c, 8 + dx, 29 + dy, true);
            }
        }
    }
    if (recent && level >= 12) {
        kso_px(c, 3, 26, true);
        kso_px(c, 13, 26, true);
        kso_px(c, 1, 23, true);
        kso_px(c, 15, 23, true);
    }
    kso_draw_text(c, 0, 60, "ACT", true);
}

static int recency_lit(uint32_t age_ms) {
    uint32_t elapsed = age_ms / LINK_RECENCY_STEP_MS;
    if (elapsed >= (uint32_t)LINK_RECENCY_BARS) return 0;
    return LINK_RECENCY_BARS - (int)elapsed;
}

/* Recency-bar clock: tracks lit-count changes for the grow/fade beats. */
static struct {
    int lit;
    int prev;
    uint32_t ms;
    uint8_t primed;
} rc;

static void draw_recency(kso_canvas_t *c, const kso_state_t *s, uint32_t age_ms) {
    int lit = recency_lit(age_ms);
    if (rc.primed == 0u || rc.lit != lit) {
        rc.prev = rc.primed ? rc.lit : lit;
        rc.lit = lit;
        rc.ms = s->now_ms;
        rc.primed = 1u;
    }
    uint32_t age = s->now_ms - rc.ms;

    kso_draw_text_centered(c, 32, 91, "RECENCY", true);
    for (int i = 0; i < LINK_RECENCY_BARS; i++) {
        int h = 5 + i;
        int x = 4 + i * 8;
        int y = 113 - h;
        kso_rect(c, x, y, 4, h, true);
        if (i < lit) {
            /* Hero: newly-lit bars grow upward on an ease-out, staggered
             * 100 ms (400 ms total, under the 500 ms cap). */
            bool is_new = i >= rc.prev;
            if (is_new && age < 600u) {
                uint32_t start = (uint32_t)(i % 5) * LK_STAGGER_MS;
                if (age < start) continue;
                uint32_t t = age - start;
                if (t > LK_GROW_MS) t = LK_GROW_MS;
                int p = ease_out((int)(t * 256u / LK_GROW_MS));
                int hh = (h * p) / 256;
                if (hh < 1) hh = 1;
                kso_fill_rect(c, x + 1, 113 - hh, 2, hh, true);
                continue;
            }
            kso_fill_rect(c, x + 1, y + 1, 2, h - 2, true);
        } else if (i < rc.prev && age < LK_FADE_MS) {
            /* Follow-through: a bar that just turned off Bayer-fades out. */
            int level = 16 - (int)(age * 16u / LK_FADE_MS);
            for (int yy = y + 1; yy < y + h - 1; yy++) {
                for (int xx = x + 1; xx < x + 3; xx++) {
                    if (fade_hit(xx, yy, level)) kso_px(c, xx, yy, true);
                }
            }
        }
    }
    kso_hline(c, 2, 115, 60, true);
}

/* Pill clock for the ACTIVE/IDLE Bayer crossfade at the recency boundary. */
static struct {
    uint8_t active;
    uint32_t ms;
    uint8_t primed;
} pill;

static void pill_fade(kso_canvas_t *c, int x, int y, int w, int h,
                      const char *text, int level) {
    if (level <= 0) return;
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++) {
            if (fade_hit(x + i, y + j, level)) kso_px(c, x + i, y + j, true);
        }
    }
    kso_draw_text_centered(c, x + w / 2, y + 3, text, level < 8);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age_ms = press_age_ms(s);
    bool recent = typing_recent(s, age_ms);
    bool left_busy = s->left_presses >= s->right_presses;

    draw_header(c, left_busy);
    draw_plug(c, true);
    /* Upper packets leave toward the inner/right edge; lower ones arrive. */
    draw_trace(c, s, LINK_LEFT_TRACE_X, recent, left_busy);
    draw_antenna(c, s, recent);

    kso_draw_text_centered(c, 32, 70, "L PRESSES", true);
    draw_u32_centered(c, 32, 82, s->left_presses);
    kso_draw_text_centered(c, 32, 96, "2X2 DATA", true);

    /* ACTIVE/IDLE pill: Bayer-crossfades over 200 ms at the boundary. */
    if (pill.primed == 0u || pill.active != (uint8_t)recent) {
        pill.active = (uint8_t)recent;
        pill.ms = s->now_ms;
        pill.primed = 1u;
    }
    uint32_t page = s->now_ms - pill.ms;
    kso_round_rect(c, 10, 110, 44, 13, 6, true);
    if (page < LK_PILL_MS) {
        int out_level = 16 - (int)(page * 16u / LK_PILL_MS);
        int in_level = (int)(page * 16u / LK_PILL_MS);
        pill_fade(c, 10, 110, 44, 13, recent ? "IDLE" : "ACTIVE", out_level);
        pill_fade(c, 10, 110, 44, 13, recent ? "ACTIVE" : "IDLE", in_level);
    } else {
        pill_fade(c, 10, 110, 44, 13, recent ? "ACTIVE" : "IDLE", 16);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age_ms = press_age_ms(s);
    bool recent = typing_recent(s, age_ms);
    bool left_busy = s->left_presses >= s->right_presses;

    draw_header(c, left_busy);
    draw_plug(c, false);
    /* Upper packets arrive from the inner/left edge; lower ones leave. */
    draw_trace(c, s, LINK_RIGHT_TRACE_X, recent, left_busy);

    kso_draw_text_centered(c, 32, 68, "R PRESSES", true);
    draw_u32_centered(c, 32, 80, s->right_presses);
    draw_recency(c, s, age_ms);
    kso_draw_text(c, 3, 119, "WPM", true);
    draw_u32_right(c, 61, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
