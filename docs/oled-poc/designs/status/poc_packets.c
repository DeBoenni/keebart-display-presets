// Animation: balanced
/*
 * PoC 930 — "Split Link Packets" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and sleep
 * after 60 s. Every frame is derived from the state snapshot and now_ms; no
 * persistent state is kept. Recent typing sends 2x2 packets over a dotted
 * two-lane cable. WPM tightens packet spacing, and the larger L/R press
 * counter selects the busier direction (ties favor L->R).
 *
 * Left:  inner-edge plug with upper-lane packets leaving toward the right
 *        screen edge and lower-lane packets arriving, L counter, link status,
 *        and a small activity antenna with a blinking dot.
 * Right: inner-edge plug with upper-lane packets arriving from the left
 *        screen edge and lower-lane packets leaving, R counter, recency bars,
 *        and WPM.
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

/* Higher WPM means shorter spacing; the busier lane also moves faster. */
static uint32_t packet_spacing(uint8_t wpm, bool busy) {
    uint32_t spacing = 24u - ((uint32_t)wpm * 16u) / 255u;
    if (!busy) spacing += 8u;
    return spacing;
}

/* Lane 0 travels L->R; lane 1 travels R->L. Both halves share the phase. */
static void draw_packet_lane(kso_canvas_t *c, const kso_state_t *s,
                             int trace_x, int lane, bool busy) {
    uint32_t spacing = packet_spacing(s->wpm, busy);
    uint32_t count = ((uint32_t)LINK_TRACE_LEN + spacing - 1u) / spacing;
    uint32_t travel = s->now_ms / (busy ? 55u : 110u);
    if (count > 4u) count = 4u;

    for (uint32_t i = 0u; i < count; i++) {
        uint32_t hash = packet_hash((uint32_t)lane * 19u + i * 7u);
        uint32_t offset = i * spacing + (hash & 3u);
        uint32_t pos = (travel + offset) % (uint32_t)LINK_TRACE_LEN;
        int x = trace_x + (lane == 0 ? (int)pos
                                    : (int)((uint32_t)LINK_TRACE_LEN - 1u - pos));
        int y = (lane == 0 ? LINK_UPPER_Y : LINK_LOWER_Y) - 1;
        kso_fill_rect(c, x, y, 2, 2, true);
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

static void draw_antenna(kso_canvas_t *c, const kso_state_t *s, bool recent) {
    uint32_t phase = s->now_ms / (recent ? 90u : 400u);
    bool lit = kso_sin32(phase) >= 0;

    kso_line(c, 8, 54, 8, 33, true);
    kso_px(c, 5, 51, true);
    kso_px(c, 11, 51, true);
    if (lit) kso_fill_circle(c, 8, 29, 2, true);
    else kso_px(c, 8, 29, true);
    if (recent && lit) {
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

static void draw_recency(kso_canvas_t *c, uint32_t age_ms) {
    int lit = recency_lit(age_ms);
    kso_draw_text_centered(c, 32, 91, "RECENCY", true);
    for (int i = 0; i < LINK_RECENCY_BARS; i++) {
        int h = 5 + i;
        int x = 4 + i * 8;
        int y = 113 - h;
        kso_rect(c, x, y, 4, h, true);
        if (i < lit) kso_fill_rect(c, x + 1, y + 1, 2, h - 2, true);
    }
    kso_hline(c, 2, 115, 60, true);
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
    kso_round_rect(c, 10, 110, 44, 13, 6, true);
    kso_draw_text_centered(c, 32, 113, recent ? "ACTIVE" : "IDLE", true);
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
    draw_recency(c, age_ms);
    kso_draw_text(c, 3, 119, "WPM", true);
    draw_u32_right(c, 61, 119, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
