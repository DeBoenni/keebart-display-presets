// Animation: balanced
/*
 * PoC 930 — "Cross-Half Courier" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after
 * 60 s. The animation clock is quantized to 100/500 ms and frozen at 60 s.
 * Only the previous two press counters are retained, to recover which half
 * advanced; packet travel, decoding and idle motion otherwise derive entirely
 * from the state snapshot and now_ms. Counter ties use a hash of last_key.
 *
 * Left:  a four-lane dotted conveyor rises toward the right-edge port. A
 *        left press sends a packet up; a right press brings one down to the
 *        bracketed receiving dock and its clipped last_key label. Modifier
 *        bits add edge pixels to the 2x2 packet core; layer selects its lane.
 * Right: the reverse conveyor descends toward the left-edge port. Incoming
 *        packets unfold column-by-column into a 2x-scaled 5x7 font glyph
 *        above eight deterministic delivered-packet pips.
 *
 * Motion: ease-in-out for the packet travel (a move that stays on screen),
 *         ease-out for every entrance; linear only inside the ambient signal
 *         dots (continuous loops, per spec).
 *         Hero:    the packet — each launch takes a 100 ms anticipation
 *                  hold-back 2 px behind the start, then travels 2400 ms on
 *                  an ease-in-out curve along an arc (perpendicular sine
 *                  offset, 2 px), Bayer-fading in over its first 200 ms.
 *         Support: the decode — after a 100 ms docked hold (follow-through
 *                  beat), the glyph unfolds column-by-column on an ease-out
 *                  over 600 ms; the newest delivered pip pops 100 ms after
 *                  the decode completes.
 *         Texture: the sine signal dots beside the track (slow ambient loop).
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define COURIER_ANTIC_MS   100u    /* anticipation hold-back */
#define COURIER_TRAVEL_MS  2500u   /* 100 ms antic + 2400 ms eased move */
#define COURIER_DOCK_MS    100u    /* docked hold before decoding */
#define COURIER_DECODE_MS  600u
#define COURIER_POP_MS     200u    /* delivered-pip pop after decode */
#define COURIER_ACTIVE_MS  10000u
#define COURIER_SLEEP_MS   60000u

#define COURIER_SENDER_NONE  0u
#define COURIER_SENDER_LEFT  1u
#define COURIER_SENDER_RIGHT 2u

#define COURIER_LEFT_X     42
#define COURIER_LEFT_TOP   26
#define COURIER_LEFT_BOT   84
#define COURIER_RIGHT_X    4
#define COURIER_RIGHT_TOP  62
#define COURIER_RIGHT_BOT  108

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

/* Symmetric ease-in-out built on the half-sine. Maps [0,256] to [0,256]. */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;
    return 128 - (kso_sin32((uint32_t)(phase + 8)) * 128) / 127;
}

typedef struct {
    uint32_t left;
    uint32_t right;
    uint8_t sender;
    bool valid;
} courier_history_t;

static courier_history_t g_courier;

_Static_assert(sizeof(courier_history_t) <= 32u, "courier history exceeds 32 bytes");

static uint32_t courier_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static uint32_t courier_key_hash(const char *key) {
    uint32_t h = 97u;
    for (int i = 0; i < 32 && key[i] != '\0'; i++) {
        h = h * 2654435761u + (unsigned char)key[i];
    }
    return h;
}

/* Recover the latest sender from counter deltas. On the first snapshot the
 * dominant counter is the best available fallback; equal counters use the
 * key hash. If both halves advance together, the larger delta wins. */
static uint8_t courier_sender(const kso_state_t *s) {
    uint32_t left = s->left_presses;
    uint32_t right = s->right_presses;

    if (!g_courier.valid) {
        g_courier.valid = true;
        if (left == 0u && right == 0u) {
            g_courier.sender = COURIER_SENDER_NONE;
        } else if (left != right) {
            g_courier.sender = left > right ? COURIER_SENDER_LEFT
                                            : COURIER_SENDER_RIGHT;
        } else {
            g_courier.sender = (courier_key_hash(s->last_key) & 1u) != 0u
                             ? COURIER_SENDER_RIGHT : COURIER_SENDER_LEFT;
        }
    } else if (left != g_courier.left || right != g_courier.right) {
        uint32_t delta_left = left - g_courier.left;
        uint32_t delta_right = right - g_courier.right;
        if (left == 0u && right == 0u) {
            g_courier.sender = COURIER_SENDER_NONE;
        } else if (delta_left > delta_right) {
            g_courier.sender = COURIER_SENDER_LEFT;
        } else if (delta_right > delta_left) {
            g_courier.sender = COURIER_SENDER_RIGHT;
        } else if (delta_left != 0u) {
            g_courier.sender = (courier_key_hash(s->last_key) & 1u) != 0u
                             ? COURIER_SENDER_RIGHT : COURIER_SENDER_LEFT;
        }
    }

    g_courier.left = left;
    g_courier.right = right;
    return g_courier.sender;
}

/* Unsigned subtraction handles timer wrap; the high bit rejects future or
 * unknown timestamps such as the idle harness frame. */
static bool courier_age(const kso_state_t *s, uint32_t *age) {
    uint32_t elapsed = s->now_ms - s->last_press_ms;
    if (s->last_press_ms == 0u || elapsed > 0x7fffffffu) return false;
    *age = elapsed;
    return true;
}

static uint32_t courier_clock(const kso_state_t *s) {
    uint32_t age = 0u;
    bool valid = courier_age(s, &age);
    uint32_t now = s->now_ms;
    uint32_t step = ((valid && age < COURIER_ACTIVE_MS) || s->wpm > 0u)
                  ? 100u : 500u;
    if (valid && age >= COURIER_SLEEP_MS) {
        now = s->last_press_ms + COURIER_SLEEP_MS;
        step = 500u;
    }
    return now - now % step;
}

static void courier_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    } while (value != 0u && i > 0);
    kso_draw_text(c, x, y, buf + i, true);
}

/* Display counters are compact; sender detection always uses full values. */
static void courier_draw_footer(kso_canvas_t *c, const kso_state_t *s,
                                int y, bool left_first) {
    uint32_t first = left_first ? s->left_presses : s->right_presses;
    uint32_t second = left_first ? s->right_presses : s->left_presses;
    kso_draw_char(c, 2, y, left_first ? 'L' : 'R', true);
    courier_draw_u32(c, 8, y, first % 10000u);
    kso_draw_char(c, 34, y, left_first ? 'R' : 'L', true);
    courier_draw_u32(c, 40, y, second % 10000u);
}

static void courier_draw_mods(kso_canvas_t *c, int y, uint8_t mods) {
    for (int i = 0; i < 4; i++) {
        bool active = (mods & (uint8_t)(1u << i)) != 0u;
        kso_draw_char(c, 41 + i * 6, y, active ? "CSAG"[i] : '-', true);
    }
}

/* Open corner brackets keep the docks visually distinct from plain rects. */
static void courier_brackets(kso_canvas_t *c, int x, int y, int w, int h) {
    const int corner = 8;
    kso_hline(c, x, y, corner, true);
    kso_vline(c, x, y, corner, true);
    kso_hline(c, x + w - corner, y, corner, true);
    kso_vline(c, x + w - 1, y, corner, true);
    kso_hline(c, x, y + h - 1, corner, true);
    kso_vline(c, x, y + h - corner, corner, true);
    kso_hline(c, x + w - corner, y + h - 1, corner, true);
    kso_vline(c, x + w - 1, y + h - corner, corner, true);
}

static void courier_track(kso_canvas_t *c, int base_x, int top, int bottom,
                          uint8_t layer) {
    for (int lane = 0; lane < 4; lane++) {
        int x = base_x + lane * 5;
        for (int y = top; y <= bottom; y += 4) kso_px(c, x, y, true);
        kso_px(c, x, top - 2, true);
        kso_px(c, x, bottom + 2, true);
        if (lane == (int)(layer & 3u)) {
            kso_hline(c, x - 1, top - 3, 4, true);
            kso_hline(c, x - 1, bottom + 3, 4, true);
        }
    }
}

/* The core is always 2x2. CTRL/SHIFT/ALT/GUI add distinct left/right nubs,
 * giving all 16 modifier combinations a different silhouette. level 0..16
 * gates every pixel through the Bayer dither so the packet can fade in. */
static void courier_packet(kso_canvas_t *c, int x, int y, uint8_t mods, int level) {
    for (int dy = 0; dy < 2; dy++) {
        for (int dx = 0; dx < 2; dx++) {
            if (fade_hit(x + dx, y + dy, level)) kso_px(c, x + dx, y + dy, true);
        }
    }
    if ((mods & KSO_MOD_CTRL) != 0u && fade_hit(x - 1, y, level)) {
        kso_px(c, x - 1, y, true);
    }
    if ((mods & KSO_MOD_SHIFT) != 0u && fade_hit(x + 2, y, level)) {
        kso_px(c, x + 2, y, true);
    }
    if ((mods & KSO_MOD_ALT) != 0u && fade_hit(x - 1, y + 1, level)) {
        kso_px(c, x - 1, y + 1, true);
    }
    if ((mods & KSO_MOD_GUI) != 0u && fade_hit(x + 2, y + 1, level)) {
        kso_px(c, x + 2, y + 1, true);
    }
}

static void courier_signal(kso_canvas_t *c, int x, int y,
                           uint32_t clock, uint32_t phase) {
    int dy = (kso_sin32(clock / 200u + phase) * 5) / 127;
    kso_px(c, x, y + dy, true);
}

/* Draw at most five source columns, each scaled to 2x2 pixels. */
static void courier_glyph(kso_canvas_t *c, int x, int y, char ch, int columns) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    for (int col = 0; col < columns && col < 5; col++) {
        uint8_t bits = KSO_FONT_5X7[u - 32u][col];
        for (int row = 0; row < 7; row++) {
            if ((bits & (uint8_t)(1u << row)) != 0u) {
                kso_fill_rect(c, x + col * 2, y + row * 2, 2, 2, true);
            }
        }
    }
}

static void courier_left_port(kso_canvas_t *c) {
    kso_hline(c, 45, 20, 17, true);
    kso_line(c, 58, 17, 62, 20, true);
    kso_line(c, 58, 23, 62, 20, true);
}

static void courier_right_port(kso_canvas_t *c) {
    kso_hline(c, 2, 114, 18, true);
    kso_line(c, 6, 111, 2, 114, true);
    kso_line(c, 6, 117, 2, 114, true);
}

/* Hero travel: 100 ms anticipation hold-back, then an ease-in-out move along
 * an arc (perpendicular sine offset), Bayer-fading in over the first 200 ms
 * of the move. Returns the packet y; *out_x gets the arced lane x. */
static int courier_travel_y(uint32_t age, int top, int bottom, bool upward,
                            int lane_x, int *out_x, int *out_level) {
    int travel = bottom - top;
    int offset;
    int arc = 0;
    int level = 16;
    if (age < COURIER_ANTIC_MS) {
        offset = -2;                       /* anticipation: hold back 2 px */
    } else {
        uint32_t t = age - COURIER_ANTIC_MS;
        int p = ease_in_out((int)(t * 256u / (COURIER_TRAVEL_MS - COURIER_ANTIC_MS)));
        offset = (p * travel) / 256;
        arc = (kso_sin32((uint32_t)((p * 16) / 256)) * 2) / 127;
        if (t < 200u) level = (int)(t * 16u / 200u);
    }
    *out_x = lane_x + arc;
    *out_level = level;
    return upward ? bottom - offset : top + offset;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t sender = courier_sender(s);
    uint32_t clock = courier_clock(s);
    uint32_t age = 0u;
    bool have_age = courier_age(s, &age);
    int lane_x = COURIER_LEFT_X + (int)(s->layer & 3u) * 5;

    kso_draw_text_centered(c, 32, 2, "COURIER", true);
    kso_draw_text(c, 3, 12, "LANE", true);
    kso_draw_char(c, 29, 12, (char)('0' + (s->layer & 3u)), true);
    courier_draw_mods(c, 12, s->mods);
    courier_left_port(c);
    courier_track(c, COURIER_LEFT_X, COURIER_LEFT_TOP, COURIER_LEFT_BOT, s->layer);

    const char *activity = sender == COURIER_SENDER_LEFT ? "SEND"
                        : sender == COURIER_SENDER_RIGHT ? "RECV" : "IDLE";
    kso_draw_text_centered(c, 20, 32, "L > R", true);
    kso_draw_text_centered(c, 20, 45, activity, true);
    kso_draw_text_centered(c, 20, 60, "PACKET", true);
    courier_packet(c, 19, 72, s->mods, 16);
    courier_signal(c, 37, 52, clock, 0u);

    if (have_age && sender != COURIER_SENDER_NONE) {
        if (age < COURIER_TRAVEL_MS) {
            int px, level;
            int y = courier_travel_y(age, COURIER_LEFT_TOP, COURIER_LEFT_BOT,
                                     sender == COURIER_SENDER_LEFT,
                                     lane_x, &px, &level);
            courier_packet(c, px, y, s->mods, level);
        } else if (age < COURIER_TRAVEL_MS + COURIER_DOCK_MS + COURIER_DECODE_MS) {
            /* Docked hold (100 ms follow-through beat) then the port rest. */
            if (sender == COURIER_SENDER_LEFT) courier_packet(c, 60, 20, s->mods, 16);
            else courier_packet(c, 56, 92, s->mods, 16);
        }
    }

    courier_brackets(c, 2, 90, 59, 25);
    kso_draw_text(c, 6, 93, "RX DOCK", true);
    const char *key = s->last_key[0] != '\0' ? s->last_key : "WAIT";
    kso_draw_marquee_centered(c, 6, 52, 103, key, clock, true);
    courier_draw_footer(c, s, 120, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint8_t sender = courier_sender(s);
    uint32_t clock = courier_clock(s);
    uint32_t age = 0u;
    bool have_age = courier_age(s, &age);
    int lane_x = COURIER_RIGHT_X + (int)(s->layer & 3u) * 5;

    kso_draw_text_centered(c, 32, 2, "DECODER", true);
    kso_draw_text(c, 3, 12, "L > RX", true);
    courier_draw_mods(c, 12, s->mods);
    courier_brackets(c, 25, 20, 37, 35);

    /* Decode: after the travel plus the 100 ms docked hold, the glyph
     * unfolds column-by-column on an ease-out over 600 ms. */
    int reveal = 5;
    if (have_age) {
        if (age < COURIER_TRAVEL_MS + COURIER_DOCK_MS) {
            reveal = 0;
        } else {
            uint32_t decode_age = age - COURIER_TRAVEL_MS - COURIER_DOCK_MS;
            if (decode_age >= COURIER_DECODE_MS) reveal = 5;
            else reveal = (ease_out((int)(decode_age * 256u / COURIER_DECODE_MS)) * 5) / 256;
        }
    }
    char key = s->last_key[0] != '\0' ? s->last_key[0] : '-';
    if (reveal == 0) kso_draw_text_centered(c, 43, 27, "WAIT", true);
    else courier_glyph(c, 38, 23, key, reveal);
    if (have_age && age >= COURIER_TRAVEL_MS + COURIER_DOCK_MS &&
        age < COURIER_TRAVEL_MS + COURIER_DOCK_MS + COURIER_DECODE_MS && reveal < 5) {
        kso_vline(c, 38 + reveal * 2, 22, 17, true);
    }

    kso_draw_text_centered(c, 43, 39, "DELIV", true);
    /* Follow-through: the newest delivered pip pops 100 ms after the decode
     * completes, growing on an ease-out over 200 ms. */
    uint32_t cycle = COURIER_TRAVEL_MS + COURIER_DOCK_MS + COURIER_DECODE_MS;
    bool popping = have_age && age >= cycle && age < cycle + COURIER_POP_MS;
    uint32_t pop_age = popping ? age - cycle : 0u;
    for (int i = 0; i < 8; i++) {
        uint32_t sequence = s->left_presses - (uint32_t)i;
        bool on = (courier_hash(sequence) & 1u) != 0u;
        if (i == 0 && on && popping) {
            int p = ease_out((int)(pop_age * 256u / COURIER_POP_MS));
            int w = (2 * p) / 256;
            if (w < 1) w = 1;
            kso_fill_rect(c, 27, 48, w, 3, true);
        } else if (on) {
            kso_fill_rect(c, 27 + i * 4, 48, 2, 3, true);
        } else {
            kso_rect(c, 27 + i * 4, 48, 2, 3, true);
        }
    }

    courier_track(c, COURIER_RIGHT_X, COURIER_RIGHT_TOP, COURIER_RIGHT_BOT, s->layer);
    courier_right_port(c);
    courier_signal(c, 23, 82, clock, 11u);

    if (have_age && sender != COURIER_SENDER_NONE) {
        if (age < COURIER_TRAVEL_MS) {
            int px, level;
            int y = courier_travel_y(age, COURIER_RIGHT_TOP, COURIER_RIGHT_BOT,
                                     sender == COURIER_SENDER_RIGHT,
                                     lane_x, &px, &level);
            courier_packet(c, px, y, s->mods, level);
        } else if (age < COURIER_TRAVEL_MS + COURIER_DOCK_MS + COURIER_DECODE_MS) {
            if (sender == COURIER_SENDER_RIGHT) courier_packet(c, 2, 112, s->mods, 16);
            else courier_packet(c, 56, 56, s->mods, 16);
        }
    }

    courier_draw_footer(c, s, 120, false);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
