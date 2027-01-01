// Animation: always
/*
 * PoC 225 — "Quantum Realm" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: ~10 fps while awake. This original geometric sci-fi homage uses
 * no franchise sprite, logo, or insignia. Every frame is integer-only and
 * stateless from the state snapshot. WPM shortens the 4.8..2.4 s shrink cycle;
 * a recent press adds an immediate one-ring collapse pulse.
 *
 * Left:  seven rotated square rings march inward toward an original tiny human
 *        silhouette. Hashed particles crawl along the square perimeters and
 *        spiral inward as their rings shrink. The last 400 ms of each cycle
 *        adds one eased collapse step before the tunnel resets.
 * Right: a live SCALE 1:16 through 1:99 readout derived from cycle/pulse phase,
 *        three tilted dashed elliptical trails with moving subatomic dots,
 *        pulse status, and a three-digit WPM readout.
 *
 * Motion: ease-in family on the collapse (accelerating inward) and the press
 *         pulse decay; the inward march itself is a continuous loop. Hero =
 *         the end-of-cycle collapse pulse; support = crawling particles and
 *         the Bayer-faded alert frame; texture = orbit dots and twinkle.
 *         Anticipation: one 100 ms frame before the collapse the rings pull
 *         back outward half a step. Follow-through: the silhouette settles
 *         1 px for one frame after the collapse completes. All durations are
 *         multiples of 100 ms.
 */
#include "oled_canvas.h"

#define QR_CYCLE_MAX_MS     4800u
#define QR_CYCLE_MIN_MS     2400u
#define QR_PULSE_MS          400u
#define QR_PRESS_PULSE_MS    300u
#define QR_RING_COUNT          7u
#define QR_SUBSTEP           256u
#define QR_TRAVEL_MAX        (QR_RING_COUNT * QR_SUBSTEP)
#define QR_OUTER_HALF          30
#define QR_INNER_HALF           4
#define QR_CX                  32
#define QR_CY                  64
#define QR_RIGHT_CY            62
#define QR_PARTICLE_COUNT     12u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) ----------------------
 * Easing on the 32-step sine table, t in [0,256] -> [0,256]; Bayer 4x4
 * ordered dither simulates opacity on the 1-bit panel.
 * ------------------------------------------------------------------------ */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}

/* Lit when the ordered Bayer threshold is below level (0..16). */
static void dither_px(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 ||
        BAYER4[((unsigned)y & 3u) * 4u + ((unsigned)x & 3u)] < (unsigned)level) {
        kso_px(c, x, y, true);
    }
}

typedef struct {
    uint32_t period;
    uint32_t phase;
    uint32_t travel;
    uint32_t pulse;
} qr_timing_t;

/* Original 8x15 generic human silhouette, row-major and MSB-first. */
static const uint8_t QR_FIGURE[15] = {
    0x18, 0x3C, 0x3C, 0x18, 0x3C, 0x7E, 0x99, 0x99,
    0x18, 0x18, 0x24, 0x24, 0x24, 0x42, 0xC3
};

static const int8_t QR_ORBIT_RX[3] = {25, 18, 12};
static const int8_t QR_ORBIT_RY[3] = {9, 18, 24};
static const int8_t QR_ORBIT_TILT[3] = {0, 3, 14};

static uint32_t qr_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* All animation timing has one owner so both halves agree on the pulse. */
static qr_timing_t qr_timing_for(const kso_state_t *s) {
    qr_timing_t t;
    uint32_t wpm = s->wpm;
    if (wpm > 120u) wpm = 120u;
    /* WPM shortening quantized to whole 100 ms frames. */
    t.period = QR_CYCLE_MAX_MS - (wpm / 5u) * 100u;
    if (t.period < QR_CYCLE_MIN_MS) t.period = QR_CYCLE_MIN_MS;
    t.phase = s->now_ms % t.period;

    /* Hero collapse: the final 400 ms ease in, accelerating inward. */
    t.pulse = 0u;
    if (t.phase >= t.period - QR_PULSE_MS) {
        int p = ease_in((int)((t.phase - (t.period - QR_PULSE_MS)) *
                              256u / QR_PULSE_MS));
        t.pulse = (uint32_t)p * QR_SUBSTEP / 256u;
    }
    /* Press pulse: an immediate hit that decays on an ease-in tail. */
    if (s->last_press_ms != 0u) {
        uint32_t age = s->now_ms - s->last_press_ms;
        if (age < QR_PRESS_PULSE_MS) {
            int remaining = (int)((QR_PRESS_PULSE_MS - age) * 256u /
                                  QR_PRESS_PULSE_MS);
            t.pulse += (uint32_t)ease_in(remaining) * QR_SUBSTEP / 256u;
        }
    }
    t.travel = t.phase * QR_TRAVEL_MAX / t.period + t.pulse;
    /* Anticipation: one 100 ms frame before the collapse, the rings pull
     * back outward half a step (counter-move before the inward surge). */
    if (t.phase >= t.period - QR_PULSE_MS - 100u &&
        t.phase < t.period - QR_PULSE_MS) {
        t.travel -= QR_SUBSTEP / 2u;
    }
    return t;
}

/* Fixed-point depth 0..QR_TRAVEL_MAX maps to an integer square half-size. */
static int qr_ring_half(uint32_t travel, uint32_t ring) {
    uint32_t pos = (travel + ring * QR_SUBSTEP) % QR_TRAVEL_MAX;
    return QR_INNER_HALF +
           (int)((QR_TRAVEL_MAX - pos) * (QR_OUTER_HALF - QR_INNER_HALF) /
                 QR_TRAVEL_MAX);
}

static void qr_rotate(int x, int y, uint32_t angle, int *rx, int *ry) {
    int sn = kso_sin32(angle);
    int cs = kso_sin32(angle + 8u);
    *rx = (x * cs - y * sn) / 127;
    *ry = (x * sn + y * cs) / 127;
}

/* Map 0..255 around a square perimeter, then rotate it around the origin. */
static void qr_square_point(int half, uint32_t u, uint32_t angle, int *x, int *y) {
    int px;
    int py;
    u &= 255u;
    int along = (int)(u & 63u);
    int d = 2 * half * along / 64 - half;
    switch ((u >> 6) & 3u) {
        case 0u: px = d;  py = -half; break;
        case 1u: px = half; py = d;  break;
        case 2u: px = -d; py = half; break;
        default: px = -half; py = -d; break;
    }
    qr_rotate(px, py, angle, x, y);
}

static void qr_draw_ring(kso_canvas_t *c, int half, uint32_t angle) {
    int xs[4];
    int ys[4];
    for (uint32_t corner = 0u; corner < 4u; corner++) {
        qr_square_point(half, corner * 64u, angle, &xs[corner], &ys[corner]);
    }
    for (uint32_t corner = 0u; corner < 4u; corner++) {
        uint32_t next = (corner + 1u) & 3u;
        kso_line(c, QR_CX + xs[corner], QR_CY + ys[corner],
                 QR_CX + xs[next], QR_CY + ys[next], true);
    }
}

static void qr_draw_particles(kso_canvas_t *c, const kso_state_t *s,
                              uint32_t travel) {
    for (uint32_t i = 0u; i < QR_PARTICLE_COUNT; i++) {
        uint32_t h = qr_hash(i + 1u);
        uint32_t ring = i % QR_RING_COUNT;
        int half = qr_ring_half(travel, ring);
        uint32_t angle = s->now_ms / 200u + ring * 3u;
        uint32_t u = h + s->now_ms / 100u + travel / 8u;
        int x;
        int y;

        if ((i & 1u) == 0u) {
            qr_square_point(half, u + 253u, angle, &x, &y);
            kso_px(c, QR_CX + x, QR_CY + y, true);
        }
        qr_square_point(half, u, angle, &x, &y);
        kso_px(c, QR_CX + x, QR_CY + y, true);
        if ((h & 3u) == 0u) {
            kso_px(c, QR_CX + x + 1, QR_CY + y, true);
            kso_px(c, QR_CX + x, QR_CY + y + 1, true);
        }
    }
}

static void qr_orbit_point(int rx, int ry, uint32_t phase, uint32_t tilt,
                           int *x, int *y) {
    int ex = kso_sin32(phase) * rx / 127;
    int ey = kso_sin32(phase + 8u) * ry / 127;
    qr_rotate(ex, ey, tilt, x, y);
    *x += QR_CX;
    *y += QR_RIGHT_CY;
}

static void qr_draw_orbits(kso_canvas_t *c, const kso_state_t *s) {
    for (uint32_t orbit = 0u; orbit < 3u; orbit++) {
        int rx = QR_ORBIT_RX[orbit];
        int ry = QR_ORBIT_RY[orbit];
        uint32_t tilt = (uint32_t)QR_ORBIT_TILT[orbit];

        /* Eight short dashes leave dark gaps between the elliptical arcs. */
        for (uint32_t step = 0u; step < 32u; step += 4u) {
            int x0;
            int y0;
            int x1;
            int y1;
            qr_orbit_point(rx, ry, step, tilt, &x0, &y0);
            qr_orbit_point(rx, ry, step + 2u, tilt, &x1, &y1);
            kso_line(c, x0, y0, x1, y1, true);
        }

        uint32_t phase = s->now_ms / (100u + orbit * 100u) +
                         orbit * 7u + qr_hash(80u + orbit);
        int x;
        int y;
        qr_orbit_point(rx, ry, phase + 30u, tilt, &x, &y);
        kso_px(c, x, y, true);
        qr_orbit_point(rx, ry, phase, tilt, &x, &y);
        kso_fill_circle(c, x, y, 1, true);
    }
    kso_fill_circle(c, QR_CX, QR_RIGHT_CY, 3, true);
    kso_px(c, QR_CX, QR_RIGHT_CY, false);
}

static int qr_scale(const qr_timing_t *t) {
    int scale = 16 + (int)(t->phase * 68u / t->period);
    scale += (int)(t->pulse / 16u);
    if (scale > 99) scale = 99;
    return scale;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    qr_timing_t t = qr_timing_for(s);
    for (uint32_t ring = 0u; ring < QR_RING_COUNT; ring++) {
        int half = qr_ring_half(t.travel, ring);
        uint32_t angle = s->now_ms / 200u + ring * 3u;
        qr_draw_ring(c, half, angle);
    }
    qr_draw_particles(c, s, t.travel);

    /* Support: the alert frame Bayer-fades with the collapse progress
     * (cycle pulse) or the press-pulse age, whichever is stronger. */
    int frame_level = 0;
    if (t.phase >= t.period - QR_PULSE_MS) {
        frame_level = 16 - (int)((t.phase - (t.period - QR_PULSE_MS)) *
                                 16u / QR_PULSE_MS);
    }
    if (s->last_press_ms != 0u) {
        uint32_t age = s->now_ms - s->last_press_ms;
        if (age < QR_PRESS_PULSE_MS) {
            int press_level = 16 - (int)(age * 16u / QR_PRESS_PULSE_MS);
            if (press_level > frame_level) frame_level = press_level;
        }
    }
    if (frame_level > 0) {
        for (int x = 1; x < 63; x++) {
            dither_px(c, x, 14, frame_level);
            dither_px(c, x, 113, frame_level);
        }
        for (int y = 14; y <= 113; y++) {
            dither_px(c, 1, y, frame_level);
            dither_px(c, 62, y, frame_level);
        }
    }

    /* Follow-through: the silhouette settles 1 px for one frame after the
     * collapse completes at the cycle wrap. */
    int settle = t.phase < 100u ? 1 : 0;

    /* A dark vanishing-point halo keeps the tiny silhouette legible. */
    kso_fill_circle(c, QR_CX, QR_CY + settle, 9, false);
    kso_blit_mask(c, QR_CX - 4, QR_CY - 7 + settle, 8, 15, QR_FIGURE, true);
    kso_hline(c, QR_CX - 5, QR_CY + 9 + settle, 11, true);

    kso_fill_rect(c, 0, 0, 64, 12, false);
    kso_draw_text_centered(c, 32, 2, "Q-REALM", true);
    kso_hline(c, 0, 12, 64, true);
    kso_fill_rect(c, 0, 116, 64, 12, false);
    kso_draw_text_centered(c, 32, 119, t.pulse != 0u ? "PULSE" : "INWARD", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    qr_timing_t t = qr_timing_for(s);
    int scale = qr_scale(&t);
    char scale_text[11] = {
        'S', 'C', 'A', 'L', 'E', ' ', '1', ':',
        (char)('0' + (scale / 10) % 10),
        (char)('0' + scale % 10),
        '\0'
    };
    char wpm_text[8] = {
        'W', 'P', 'M', ' ',
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        '\0'
    };

    qr_draw_orbits(c, s);

    kso_draw_text_centered(c, 32, 2, "QUANTUM", true);
    kso_draw_text_centered(c, 32, 13, scale_text, true);
    kso_hline(c, 0, 23, 64, true);
    kso_draw_text_centered(c, 32, 96, "SUBATOMIC", true);

    kso_fill_rect(c, 0, 106, 64, 22, false);
    kso_hline(c, 0, 106, 64, true);
    kso_draw_text_centered(c, 32, 110, t.pulse != 0u ? "PULSE" : "ORBITS", true);
    kso_draw_text_centered(c, 32, 120, wpm_text, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
