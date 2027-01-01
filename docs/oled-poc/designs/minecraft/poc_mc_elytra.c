// Animation: always
/*
 * PoC 973 — "Elytra Glide"
 * Left: a banked cloud sea with drifting wind streaks, extra speed lines
 * while typing is recent, and a right-edge altitude gauge with numeric readout.
 * Right: a flexing elytra wing silhouette over a GLIDE label, trailing motion
 * ticks and the current speed taken from WPM.
 *
 * Motion: the typing speed boost ramps in (ease-out) and back out
 * (ease-in-out) over 300 ms instead of snapping between 1x and 2x, the wing's
 * trailing edge lags the leading edge by 100 ms (follow-through), and the
 * altitude needle trails the numeric readout by 100 ms. Wind streaks and
 * motion ticks keep constant velocity on purpose (restraint). The extra
 * boost speed lines fade in and out through the 4x4 Bayer matrix
 * (kmo_dither_hline / kmo_fade_*_level) synced to the eased boost ramp,
 * instead of popping on and off.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

static uint32_t el_hash(uint32_t i) {
    return (i * 2654435761u + 17u) >> 24;
}

static void el_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

static int el_altitude(uint32_t now) {
    return (kso_sin32(now / 1500u) + 127) * 88 / 254; /* 0..88, slow drift */
}

/* Cloud sea surface: banking tilt plus two sine swells and a hash chop. */
static int el_surf_y(int x, uint32_t now) {
    int bank = kso_sin32(now / 1100u) * 8 / 127;
    int y = 86 + (x - 32) * bank / 14;
    y += kso_sin32(now / 700u + (uint32_t)x / 3u) * 3 / 127;
    y += (int)(el_hash((uint32_t)x) & 3u);
    return y;
}

static void el_cloud_sea(kso_canvas_t *c, uint32_t now) {
    for (int x = 0; x < 64; x++) {
        int y = el_surf_y(x, now);
        kso_vline(c, x, y, 128 - y, true);
    }
    /* drifting cleared flecks carve moving texture into the sea */
    for (int x = 0; x < 64; x += 3) {
        for (int y = 92; y < 128; y += 5) {
            uint32_t h = el_hash((uint32_t)(x * 31 + y));
            if ((h & 7u) == ((now / 240u + (uint32_t)x) & 7u)) kso_px(c, x, y, false);
        }
    }
    for (int x = 0; x < 64; x += 2) kso_px(c, x, el_surf_y(x, now), false);
}

/* Horizontal wind streaks sliding left; recent typing eases the speed up/down. */
static void el_streaks(kso_canvas_t *c, const kso_state_t *s) {
    /* Boost factor in per-mille: eases 1x->2x on a press, 2x->1x when it expires. */
    uint32_t since = s->now_ms - s->last_press_ms;
    uint32_t boost_pm = 1000u;
    if (since < 300u) {
        boost_pm = 1000u + (uint32_t)kmo_ease_out(since, 300u);
    } else if (since < 1500u) {
        boost_pm = 2000u;
    } else if (since < 1800u) {
        boost_pm = 2000u - (uint32_t)kmo_ease_in_out(since - 1500u, 300u);
    }
    /* Boost-line density: Bayer-dithered fade in/out synced to the eased
       boost ramp (was a binary on/off pop). */
    int xtr = 0;
    if (since < 300u) xtr = kmo_fade_in_level(since, 300u);
    else if (since < 1500u) xtr = 16;
    else if (since < 1800u) xtr = kmo_fade_out_level(since - 1500u, 300u);
    int count = 6 + (int)(s->wpm / 30u);
    if (count > 10) count = 10;
    for (int i = 0; i < count; i++) {
        uint32_t h = el_hash((uint32_t)i * 7u + 3u);
        int y = 12 + (int)((h >> 3) % 66u);
        int len = 5 + (int)((h >> 9) & 7u);
        uint32_t speed = (26u + (h & 15u)) * boost_pm / 1000u;
        int span = 64 + len + 4;
        int x = span - 1 - (int)((s->now_ms * speed / 1000u) % (uint32_t)span);
        kso_hline(c, x, y, len, true);
        if (xtr > 0) kmo_dither_hline(c, x + 2, y + 1, len, xtr);
    }
    if (xtr > 0) {
        for (int i = 0; i < 4; i++) {
            int y = 14 + i * 15 + (int)(s->now_ms / 80u % 4u);
            kmo_dither_hline(c, 2, y, 9, xtr);
        }
    }
}

static void el_gauge(kso_canvas_t *c, int alt) {
    kso_vline(c, 57, 16, 96, true);
    kso_vline(c, 59, 16, 96, true);
    for (int y = 20; y <= 108; y += 11) kso_px(c, 55, y, true);
    int my = 108 - alt;
    kso_fill_rect(c, 54, my - 1, 7, 3, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    el_streaks(c, s);
    el_cloud_sea(c, s->now_ms);
    /* HUD slot punched through the sea on the right edge */
    kso_fill_rect(c, 53, 0, 11, 128, false);
    kso_vline(c, 53, 0, 128, true);
    /* Needle trails the numeric readout by 100 ms (follow-through). */
    el_gauge(c, el_altitude(s->now_ms - 100u));
    kso_draw_text(c, 2, 2, "ALT", true);
    el_draw_u32(c, 22, 2, (uint32_t)el_altitude(s->now_ms));
}

/* Swept membrane wings filled span-wise, flexing with the same bank angle.
 * The trailing edge follows the leading edge 100 ms late (follow-through). */
static void el_wing(kso_canvas_t *c, const kso_state_t *s) {
    int bank = kso_sin32(s->now_ms / 1100u) * 6 / 127;
    int bank_lag = kso_sin32((s->now_ms - 100u) / 1100u) * 6 / 127;
    for (int dx = 0; dx <= 26; dx++) {
        int lean = bank * dx / 26;
        int lean_t = bank_lag * dx / 26;
        int y_lead = 62 - dx * 22 / 26 - lean;
        int y_trail = 62 + dx * 9 / 26 + kso_sin32((uint32_t)(dx * 96u / 26u)) * 4 / 127 + lean_t;
        kso_vline(c, 32 + dx, y_lead, y_trail - y_lead + 1, true);
        kso_vline(c, 32 - dx, y_lead, y_trail - y_lead + 1, true);
    }
    kso_fill_rect(c, 30, 58, 5, 16, true);
    kso_fill_circle(c, 32, 56, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 3; i++) {
        int x = (int)(s->now_ms / 50u + (uint32_t)i * 27u) % 60;
        kso_hline(c, x, 30 + i * 10, 4, true);
    }
    el_wing(c, s);
    kso_draw_text_centered(c, 32, 88, "GLIDE", true);
    kso_draw_text(c, 2, 102, "SPD", true);
    el_draw_u32(c, 22, 102, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
