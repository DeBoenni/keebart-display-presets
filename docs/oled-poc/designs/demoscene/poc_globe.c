// Animation: always
/*
 * PoC 321 — "Wireframe Globe" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A sphere wireframe — five latitude rings
 * plus four longitude meridians — spinning from now_ms alone through the
 * 32-step sine table, with cos(p) read as sin(p + 8). The whole globe leans
 * on a slowly wandering axis tilt and every point goes through a perspective
 * divide guarded against a zero depth, so one snapshot paints one frame.
 *
 * Left:  the full globe — rings and meridians solid, pole dots, and a
 *        Bayer-dithered ghost of the meridians one frame behind.
 * Right: an armillary view — equator ring, four meridians, the axis line
 *        through the poles, and a bead riding the equator, plus a LON
 *        degree readout.
 *
 * Motion: spin quantized to 100 ms (one phase step per frame); the axis
 * tilt wanders +/-1 step on a 48 s cycle. Hero: the turning globe.
 * Support: armillary + bead + LON telemetry (exact). Texture: ghost
 * meridians one 100 ms frame behind (follow-through softening the 10 fps
 * steps). Anticipation + follow-through: every 8000 ms a zoom heartbeat —
 * 100 ms pull-in (focal -8, wind-up), an ease-out-back bloom (overshoot
 * past +8), then an ease-out settle over 300 ms. One "wow" per 8 s.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define GLB_R     44
#define GLB_FOCAL 250
#define GLB_FOV   440
#define GLB_CX    32
#define GLB_CY    62

/* Latitude rings as (height, radius) pairs; r = sqrt(R^2 - y^2) rounded. */
static const int8_t GLB_RY[5] = {-26, -13, 0, 13, 26};
static const int8_t GLB_RR[5] = {35, 42, 44, 42, 35};

/* Perspective divide with a depth floor so a point at or behind the eye
 * cannot divide by zero or fling a coordinate off the canvas. */
static void project(int x, int y, int z, int cx, int cy, int focal, int *px, int *py) {
    int d = z + GLB_FOV;
    if (d < GLB_FOV / 2) d = GLB_FOV / 2;
    *px = cx + (x * focal) / d;
    *py = cy - (y * focal) / d;
}

/* Lean the globe frame around X by the tilt phase, then project. */
static void globe_point(int x, int y, int z, uint32_t tilt, int focal, int *px, int *py) {
    int ct = kso_sin32(tilt + 8u), st = kso_sin32(tilt);
    int yt = (y * ct - z * st) / 127;
    int zt = (y * st + z * ct) / 127;
    project(x, yt, zt, GLB_CX, GLB_CY, focal, px, py);
}

/* One latitude ring: 16 points around, closed polyline. Level 16 = solid. */
static void draw_lat_ring(kso_canvas_t *c, int yk, int r, uint32_t tilt,
                           int focal, int level) {
    int fx = 0, fy = 0, px = 0, py = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t q = (uint32_t)i * 2u;
        int x = r * kso_sin32(q + 8u) / 127;
        int z = r * kso_sin32(q) / 127;
        int cx0, cy0;
        globe_point(x, yk, z, tilt, focal, &cx0, &cy0);
        if (i == 0) { fx = cx0; fy = cy0; }
        else kmo_line_d(c, px, py, cx0, cy0, level);
        px = cx0; py = cy0;
    }
    kmo_line_d(c, px, py, fx, fy, level);
}

/* One meridian at longitude phase lon: 16 points pole to pole, closed. */
static void draw_meridian(kso_canvas_t *c, uint32_t lon, uint32_t tilt,
                          int focal, int level) {
    int fx = 0, fy = 0, px = 0, py = 0;
    for (int i = 0; i < 16; i++) {
        uint32_t q = (uint32_t)i * 2u;
        int rr = GLB_R * kso_sin32(q + 8u) / 127;
        int x = rr * kso_sin32(lon + 8u) / 127;
        int z = rr * kso_sin32(lon) / 127;
        int y = GLB_R * kso_sin32(q) / 127;
        int cx0, cy0;
        globe_point(x, y, z, tilt, focal, &cx0, &cy0);
        if (i == 0) { fx = cx0; fy = cy0; }
        else kmo_line_d(c, px, py, cx0, cy0, level);
        px = cx0; py = cy0;
    }
    kmo_line_d(c, px, py, fx, fy, level);
}

/* Axis tilt wanders +/-1 step around 2 on a 48 s cycle. */
static uint32_t tilt_of(uint32_t t) {
    int w = kso_sin32(t / 1500u);
    return (uint32_t)(2 + w / 64);
}

/* Zoom heartbeat every 8000 ms: 100 ms anticipation pull-in (-8 focal),
 * ease-out-back bloom (overshoot), ease-out settle over 300 ms. */
static int zoom_pop(uint32_t now) {
    uint32_t beat = now % 8000u;
    if (beat < 100u) return -8;
    if (beat < 400u) return -8 + 16 * kmo_ease_out_back(beat - 100u, 300u) / 1000;
    if (beat < 700u) return 8 - 8 * kmo_ease_out(beat - 400u, 300u) / 1000;
    return 0;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t spin = s->now_ms / 100u;                 /* quantized spin */
    uint32_t tilt = tilt_of(s->now_ms);
    int focal = GLB_FOCAL + zoom_pop(s->now_ms);
    int i, m;

    kso_draw_text_centered(c, 32, 1, "GLOBE", true);

    /* Follow-through: ghost meridians one 100 ms frame behind, dithered.
     * Rings are spin-invariant, so only the meridians carry the trail. */
    uint32_t gspin = (s->now_ms - 100u) / 100u;
    for (m = 0; m < 4; m++) {
        draw_meridian(c, (uint32_t)m * 8u + gspin, tilt, focal, 4);
    }

    for (i = 0; i < 5; i++) {
        draw_lat_ring(c, GLB_RY[i], GLB_RR[i], tilt, focal, 16);
    }
    for (m = 0; m < 4; m++) {
        draw_meridian(c, (uint32_t)m * 8u + spin, tilt, focal, 16);
    }
    /* pole dots */
    int px, py;
    globe_point(0, GLB_R, 0, tilt, focal, &px, &py);
    kso_fill_circle(c, px, py, 1, true);
    globe_point(0, -GLB_R, 0, tilt, focal, &px, &py);
    kso_fill_circle(c, px, py, 1, true);

    kso_draw_text_centered(c, 32, 118, "LAT/LON", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t spin = s->now_ms / 130u;                 /* own slower clock */
    uint32_t tilt = tilt_of(s->now_ms);
    int focal = GLB_FOCAL + zoom_pop(s->now_ms);
    uint32_t deg = (spin % 32u) * 45u / 4u;
    int m;

    kso_draw_text_centered(c, 32, 1, "ARMILLARY", true);

    /* equator + every other meridian, solid */
    draw_lat_ring(c, 0, GLB_R, tilt, focal, 16);
    for (m = 0; m < 8; m += 2) {
        draw_meridian(c, (uint32_t)m * 4u + spin, tilt, focal, 16);
    }
    /* ghost meridians one frame behind, dithered */
    uint32_t gspin = (s->now_ms - 100u) / 130u;
    for (m = 0; m < 8; m += 2) {
        draw_meridian(c, (uint32_t)m * 4u + gspin, tilt, focal, 4);
    }

    /* axis line through the poles, extended past them */
    int ax0, ay0, ax1, ay1;
    globe_point(0, -GLB_R - 8, 0, tilt, focal, &ax0, &ay0);
    globe_point(0, GLB_R + 8, 0, tilt, focal, &ax1, &ay1);
    kso_line(c, ax0, ay0, ax1, ay1, true);

    /* bead riding the equator, plus a dithered ghost bead one frame behind */
    uint32_t qb = s->now_ms / 60u;
    int bx = GLB_R * kso_sin32(qb + 8u) / 127;
    int bz = GLB_R * kso_sin32(qb) / 127;
    int px, py;
    globe_point(bx, 0, bz, tilt, focal, &px, &py);
    kso_fill_circle(c, px, py, 2, true);
    uint32_t gqb = (s->now_ms - 100u) / 60u;
    int gbx = GLB_R * kso_sin32(gqb + 8u) / 127;
    int gbz = GLB_R * kso_sin32(gqb) / 127;
    int gpx, gpy;
    globe_point(gbx, 0, gbz, tilt, focal, &gpx, &gpy);
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (dx * dx + dy * dy <= 4) kmo_dither_px(c, gpx + dx, gpy + dy, 6);
        }
    }

    kso_draw_text(c, 8, 114, "LON", true);
    char buf[4];
    buf[0] = (char)('0' + (int)((deg / 100u) % 10u));
    buf[1] = (char)('0' + (int)((deg / 10u) % 10u));
    buf[2] = (char)('0' + (int)(deg % 10u));
    buf[3] = '\0';
    kso_draw_text(c, 32, 114, buf, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
