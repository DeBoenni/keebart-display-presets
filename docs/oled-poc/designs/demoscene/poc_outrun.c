// Animation: balanced
/*
 * PoC 8 — "OutRun Road" (OLED 64x128, Sofle Choc Pro).
 *
 * Pseudo-3D highway drawn one scanline at a time, deterministic from now_ms.
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, sleep after 60 s.
 * Typing energy sets the scroll rate. SHIFT bends the road right, CTRL left.
 *
 * Left:  sine-curved road edges, scrolling center dashes, hash-placed posts,
 *        a striped sun, stars, and the horizon.
 * Right: WPM-derived speed digits, gear, tachometer, shift lights, trip
 *        odometer, and a curve-ahead indicator.
 *
 * Motion: all beat timers quantized to 100 ms (scroll 2 units/frame,
 * curve sway 300/400 ms, star twinkle 200 ms, shift-light chase 100 ms,
 * tach wobble 100 ms, recency boost 200 ms steps over a 2000 ms window).
 * This design was already well-animated — posts approach on a quadratic
 * depth curve (real arcs) and the shift lights chase with per-light phase
 * offsets (built-in stagger) — so changes are deliberately minimal
 * (restraint). Hero: the scrolling road. Support: posts, dashes, tach
 * needle. Texture: stars, now with a soft Bayer-dithered twinkle instead
 * of binary on/off, and shift lights gain a dithered "warming" state
 * before they light solid (eased transition). Follow-through: each post
 * drags a Bayer-dithered ghost one depth step behind it. Telemetry
 * (speed digits, gear, trip, curve label) keeps exact values — no
 * overshoot on data.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define HORIZON_Y 34
#define ROAD_ROWS 93

/* Typing energy combines WPM with a short, wrap-safe keypress recency boost
 * (200 ms steps over a 2000 ms window — quantized to 100 ms). */
static int typing_energy(const kso_state_t *s) {
    int energy = (int)s->wpm;
    if (s->last_press_ms != 0u) {
        uint32_t idle_ms = s->now_ms - s->last_press_ms;
        if (idle_ms < 2000u) {
            energy += (int)((2000u - idle_ms) / 200u);
        }
    }
    if (energy > 160) energy = 160;
    return energy;
}

/* Unsigned distance is deterministic; changing speed never stores state.
 * Quantized: 2 travel units per 100 ms frame at the base rate. */
static uint32_t road_travel(const kso_state_t *s) {
    uint32_t rate = 4u + (uint32_t)typing_energy(s) / 5u;
    return (s->now_ms / 100u) * rate * 2u;
}

static int steering(const kso_state_t *s) {
    int steer = 0;
    if ((s->mods & KSO_MOD_SHIFT) != 0u) steer++;
    if ((s->mods & KSO_MOD_CTRL) != 0u) steer--;
    return steer;
}

/* Integer perspective: zero width at the horizon, about 31 px at the bottom. */
static int road_half_width(int d) {
    return (d * 64) / (d + 96);
}

/* Integrated sine curvature gives every scanline the same bounded centerline.
 * Sway clocks quantized to 300/400 ms. */
static int road_center(int d, uint32_t now_ms, int steer) {
    int near_curve = kso_sin32(now_ms / 300u + (uint32_t)d / 9u);
    int far_curve = kso_sin32(now_ms / 400u + (uint32_t)d / 15u + 7u);
    int bend = (near_curve * d * d) / (127 * 900);
    bend += (far_curve * d) / (127 * 18);
    bend += steer * d / 8;
    if (bend > 22) bend = 22;
    if (bend < -22) bend = -22;
    return 32 + bend;
}

static void draw_sky(kso_canvas_t *c, const kso_state_t *s, int steer) {
    kso_draw_text_centered(c, 32, 2, "OUTRUN", true);
    if (steer > 0) {
        kso_draw_text_centered(c, 32, 11, "BEND RIGHT", true);
    } else if (steer < 0) {
        kso_draw_text_centered(c, 32, 11, "BEND LEFT", true);
    } else {
        kso_draw_text_centered(c, 32, 11, "TYPE TO GO", true);
    }

    for (unsigned i = 0u; i < 10u; i++) {
        uint32_t hash = (i * 2654435761u + 97u) >> 24;
        int x = (int)(hash & 63u);
        int y = 18 + (int)((hash >> 2) & 15u);
        if (x >= 23 && x <= 41 && y >= 19) continue;
        /* Soft Bayer-dithered twinkle (200 ms clock) instead of binary. */
        int tw = kso_sin32(s->now_ms / 200u + i * 4u);
        kmo_dither_px(c, x, y, 8 + tw / 16);
    }

    kso_fill_circle(c, 32, 26, 7, true);
    kso_hline(c, 24, 25, 17, false);
    kso_hline(c, 24, 29, 17, false);
    kso_hline(c, 24, 33, 17, false);
    kso_hline(c, 0, HORIZON_Y, 64, true);
}

/* Six posts approach on a quadratic depth curve; hash chooses side and gaps. */
static void draw_posts(kso_canvas_t *c, const kso_state_t *s,
                       uint32_t travel, int steer) {
    for (unsigned i = 0u; i < 6u; i++) {
        uint32_t step = travel / 24u + i * 11u;
        int phase = (int)(step % 64u);
        int d = 2 + (phase * phase * 93) / 4096;
        uint32_t identity = (step / 64u) * 6u + i;
        uint32_t hash = (identity * 2654435761u + 97u) >> 24;
        if ((hash & 7u) == 0u) continue;

        int side = (hash & 8u) != 0u ? 1 : -1;
        int offset = 2 + d / 30 + (int)(hash & 1u);
        int height = 1 + d / 20;
        int center = road_center(d, s->now_ms, steer);
        int x = center + side * (road_half_width(d) + offset);
        int y = HORIZON_Y + d;
        /* Follow-through: dithered ghost one depth step behind the post. */
        if (phase > 0) {
            int dp = 2 + ((phase - 1) * (phase - 1) * 93) / 4096;
            int cp = road_center(dp, s->now_ms, steer);
            int xp = cp + side * (road_half_width(dp) + offset);
            kmo_dither_px(c, xp, HORIZON_Y + dp, 5);
        }
        kso_vline(c, x, y - height + 1, height, true);
        kso_px(c, x - side, y - height + 1, true);
        kso_px(c, x, y + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int steer = steering(s);
    uint32_t travel = road_travel(s);
    uint32_t dash_step = travel / 16u;
    draw_sky(c, s, steer);

    for (int d = 1; d <= ROAD_ROWS; d++) {
        int y = HORIZON_Y + d;
        int center = road_center(d, s->now_ms, steer);
        int half = road_half_width(d);
        kso_px(c, center - half, y, true);
        kso_px(c, center + half, y, true);
        if (d > 36) {
            kso_px(c, center - half + 1, y, true);
            kso_px(c, center + half - 1, y, true);
        }

        /* Dash and gap lengths grow toward the viewer as the pattern scrolls. */
        int dash_len = 2 + d / 18;
        int gap_len = 2 + d / 15;
        int period = dash_len + gap_len;
        uint32_t pos = ((uint32_t)d - dash_step) % (uint32_t)period;
        if ((int)pos < dash_len) {
            int width = 1 + d / 32;
            kso_hline(c, center - width / 2, y, width, true);
        }
    }
    draw_posts(c, s, travel, steer);
}

/* Three 3x digits, centered using their scaled width rather than font width. */
static void draw_speed_digits(kso_canvas_t *c, unsigned value) {
    char digits[4];
    value %= 1000u;
    digits[0] = (char)('0' + (value / 100u) % 10u);
    digits[1] = (char)('0' + (value / 10u) % 10u);
    digits[2] = (char)('0' + value % 10u);
    digits[3] = '\0';

    const int x0 = 6;
    const int y0 = 13;
    for (int i = 0; i < 3; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)digits[i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((glyph[col] & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x0 + i * 18 + col * 3,
                                  y0 + row * 3, 3, 3, true);
                }
            }
        }
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value > 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void draw_shift_lights(kso_canvas_t *c, uint32_t now_ms, int speed) {
    int threshold = 70 - speed / 5;
    for (unsigned i = 0u; i < 6u; i++) {
        int x = 7 + (int)i * 9;
        uint32_t phase = now_ms / 100u + i * 3u + (uint32_t)(speed / 20);
        int v = kso_sin32(phase);
        if (v > threshold) {
            kso_fill_rect(c, x, 48, 5, 4, true);
        } else if (v > threshold - 24) {
            /* "Warming" state: dithered fill easing toward solid. */
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 5; dx++)
                    kmo_plot(c, x + dx, 48 + dy, 8);
        } else {
            kso_rect(c, x, 48, 5, 4, true);
        }
    }
}

static int tach_x(int cx, int radius, int phase) {
    return cx + kso_sin32((uint32_t)phase + 8u) * radius / 127;
}

static int tach_y(int cy, int radius, int phase) {
    return cy - kso_sin32((uint32_t)phase) * radius / 127;
}

static void draw_tach(kso_canvas_t *c, uint32_t now_ms, int speed) {
    const int cx = 32;
    const int cy = 75;
    const int radius = 19;
    for (int phase = 0; phase < 16; phase++) {
        kso_line(c, tach_x(cx, radius, phase), tach_y(cy, radius, phase),
                 tach_x(cx, radius, phase + 1), tach_y(cy, radius, phase + 1), true);
    }
    for (int phase = 0; phase <= 16; phase += 4) {
        kso_line(c, tach_x(cx, radius, phase), tach_y(cy, radius, phase),
                 tach_x(cx, radius - 3, phase), tach_y(cy, radius - 3, phase), true);
    }

    int tach_speed = speed > 240 ? 240 : speed;
    int needle_phase = tach_speed * 16 / 240 + kso_sin32(now_ms / 100u) / 64;
    if (needle_phase < 0) needle_phase = 0;
    if (needle_phase > 16) needle_phase = 16;
    kso_line(c, cx, cy, tach_x(cx, 15, needle_phase),
             tach_y(cy, 15, needle_phase), true);
    kso_fill_circle(c, cx, cy, 2, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int speed = (int)s->wpm * 2;
    kso_draw_text_centered(c, 32, 2, "OUTRUN", true);
    draw_speed_digits(c, (unsigned)speed);
    kso_draw_text_centered(c, 32, 37, "KM/H", true);
    draw_shift_lights(c, s->now_ms, speed);
    draw_tach(c, s->now_ms, speed);

    kso_draw_text(c, 2, 82, "GEAR", true);
    draw_u32(c, 42, 82, s->layer);

    /* Five-digit mechanical odometer; the full press count rolls at 100000. */
    uint32_t trip = (s->left_presses % 100000u +
                     s->right_presses % 100000u) % 100000u;
    char trip_digits[6];
    for (int i = 4; i >= 0; i--) {
        trip_digits[i] = (char)('0' + trip % 10u);
        trip /= 10u;
    }
    trip_digits[5] = '\0';
    kso_draw_text(c, 2, 93, "TRIP", true);
    kso_draw_text(c, 34, 93, trip_digits, true);

    int curve = steering(s) * 2 + kso_sin32(s->now_ms / 600u + 5u) / 32;
    kso_draw_text_centered(c, 32, 105, "CURVE", true);
    if (curve < 0) {
        kso_draw_text_centered(c, 32, 116, "<< LEFT", true);
    } else if (curve > 0) {
        kso_draw_text_centered(c, 32, 116, "RIGHT >>", true);
    } else {
        kso_draw_text_centered(c, 32, 116, "STRAIGHT", true);
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
