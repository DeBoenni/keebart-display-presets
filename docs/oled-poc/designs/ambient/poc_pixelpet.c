// Animation: balanced
/*
 * PoC 7 — "Pixel Pet" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, then firmware
 * sleep after 60 s. The pet itself sleeps after 5 s without a keypress and
 * wakes on the next one. Every frame is deterministic from the input state.
 *
 * Left:  a 20x24 robot in a convertible bed/treadmill. Sleeping eyes and
 *        floating Zs give way to an open eye and alternating treadmill legs.
 *        Its antenna bobs, modifiers add a hat, and lock flags become stars.
 * Right: a large expressive face with WPM-reactive mouth and a slow idle
 *        blink, plus a vertical activity vine whose height follows cadence.
 *
 * Motion: ease-out family per MOTION_SPEC.md; all periods are multiples of
 *   100 ms and all gait/bob phases advance once per 100 ms frame.
 *   HERO    — an antenna wave every 6000 ms while awake: 100 ms anticipation
 *             (the antenna holds still), a 500 ms ease-out swell (swing
 *             amplitude x3), a 300 ms hold, then a 400 ms ease-in-out
 *             settle. Asleep, the floating Zs are the hero and Bayer-fade
 *             out over 200 ms after the pet wakes (follow-through).
 *   SUPPORT — treadmill gait and belt dashes step once per frame; the eye
 *             look and vine sway ride quantized 200 ms sines; the idle
 *             blink is a deliberate 600 ms micro-interaction per the spec.
 *   TEXTURE — active lock stars pulse through Bayer dither on a 300 ms
 *             sine; the Zs rise on quantized 300..600 ms loops, staggered
 *             400 ms apart, and Bayer-fade as they climb.
 */
#include "oled_canvas.h"

/* --- Motion kit (MOTION_SPEC.md): easing + Bayer dither --- */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]; fast start, gentle settle */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;              /* first quarter sine, phase 0..8 */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* t in [0,256] -> eased [0,256]; symmetric S-curve */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;             /* half period, phase 0..15 */
    return 128 - (kso_sin32((uint32_t)phase + 8u) * 128) / 127;
}

/* 1-bit "opacity": level 0..16 via ordered 4x4 Bayer dither */
static void px_dither(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16) { kso_px(c, x, y, true); return; }
    kso_px(c, x, y, BAYER4[(y & 3) * 4 + (x & 3)] < level);
}

/* One glyph plotted through the Bayer matrix (Z fade). */
static void draw_char_dither(kso_canvas_t *c, int x, int y, char ch, int level) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = '?';
    const uint8_t *cols = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = cols[col];
        for (int row = 0; row < 7; row++) {
            if (bits & (uint8_t)(1u << row)) px_dither(c, x + col, y + row, level);
        }
    }
}

#define PET_IDLE_MS 5000u
#define PET_CYCLE 6000u

/* Antenna wave envelope; e = ms into the 6000 ms cycle.
 * [0,100) anticipation -1 (antenna stills), [100,600) ease-out swell
 * -1 -> +3, [600,900) hold +3, [900,1300) ease-in-out settle -> 0. */
static int wave_of(uint32_t e) {
    if (e < 100u) return -1;                       /* anticipation */
    if (e < 600u) {
        int t = ease_out((int)((e - 100u) * 256u / 500u));
        return -1 + (4 * t) / 256;
    }
    if (e < 900u) return 3;                        /* hold (>= 200 ms rest) */
    if (e < 1300u) {
        int t = ease_in_out((int)((e - 900u) * 256u / 400u));
        return 3 - (3 * t) / 256;
    }
    return 0;
}

static uint32_t since_press(const kso_state_t *s) {
    return s->now_ms - s->last_press_ms;
}

/* Inactive locks leave a tiny seed; active locks bloom into a four-point
 * star that pulses through Bayer dither on a 300 ms sine (TEXTURE). */
static void lock_star(kso_canvas_t *c, int x, int y, bool active, uint32_t now_ms) {
    kso_px(c, x, y, true);
    if (!active) return;
    int level = 12 + kso_sin32(now_ms / 300u + (uint32_t)x) * 4 / 127;
    px_dither(c, x - 2, y, level); px_dither(c, x - 1, y, level);
    px_dither(c, x + 1, y, level); px_dither(c, x + 2, y, level);
    px_dither(c, x, y - 2, level); px_dither(c, x, y - 1, level);
    px_dither(c, x, y + 1, level); px_dither(c, x, y + 2, level);
    px_dither(c, x - 1, y - 1, level); px_dither(c, x + 1, y - 1, level);
    px_dither(c, x - 1, y + 1, level); px_dither(c, x + 1, y + 1, level);
}

/* Floating Zs on quantized 300..600 ms loops, staggered 400 ms apart;
 * each Z Bayer-fades as it climbs, and all of them fade out over 200 ms
 * after the pet wakes (follow-through). */
static void floating_zs(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t now_ms = s->now_ms;
    int wake_fade = 16;
    uint32_t idle = since_press(s);
    if (idle < 200u) wake_fade = 16 - (int)(idle * 16u / 200u);
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        uint32_t speed = 300u + ((h >> 28) & 3u) * 100u;   /* 300..600 ms */
        uint32_t rise = (now_ms / speed + i * 4u) % 10u;
        int x = 44 + (int)((h >> 24) % 8u)
              + kso_sin32(now_ms / 300u + i * 9u) / 64;
        int y = 45 - (int)rise * 3;
        int level = (16 - (int)rise * 16 / 10) * wake_fade / 16;
        draw_char_dither(c, x, y, 'Z', level);
    }
}

/* Head + body + legs occupy a 20x24 core; antenna, arms and hat extend it.
 * The antenna rides the 6000 ms wave (HERO) and steps once per frame. */
static void draw_robot(kso_canvas_t *c, const kso_state_t *s, bool sleeping) {
    uint32_t antenna_phase = s->now_ms / (sleeping ? 200u : 100u);
    int wave = sleeping ? 0 : wave_of(s->now_ms % PET_CYCLE);
    int amp = wave > 0 ? 1 + wave : (wave < 0 ? 0 : 1);
    int tip_x = 44 + kso_sin32(antenna_phase) * amp / 64;
    int tip_y = 31 + kso_sin32(antenna_phase + 8u) * amp / 127;
    kso_line(c, 40, 42, tip_x, tip_y, true);
    kso_fill_rect(c, tip_x - 1, tip_y - 1, 2, 2, true);

    if (s->mods != 0u) {
        kso_fill_rect(c, 24, 32, 16, 5, true);
        kso_hline(c, 20, 38, 24, true);
        kso_hline(c, 22, 39, 20, true);
        for (int i = 0; i < 4; i++) {
            if ((s->mods & (uint8_t)(1u << i)) != 0u) {
                kso_px(c, 26 + i * 4, 34, false);
            }
        }
    }

    kso_round_rect(c, 22, 42, 20, 14, 3, true);
    kso_rect(c, 25, 56, 14, 6, true);
    kso_hline(c, 19, 58, 6, true);
    kso_hline(c, 39, 58, 6, true);
    kso_px(c, 28, 59, true);
    kso_px(c, 32, 59, true);
    kso_px(c, 36, 59, true);

    if (sleeping) {
        kso_hline(c, 29, 49, 7, true);
        kso_hline(c, 29, 53, 7, true);
    } else {
        kso_fill_rect(c, 30, 47, 4, 4, true);
        kso_px(c, 29, 53, true);
        kso_hline(c, 30, 54, 5, true);
        kso_px(c, 35, 53, true);
    }

    int left_lift = 0;
    int right_lift = 0;
    if (!sleeping) {
        int gait = kso_sin32(s->now_ms / 100u);   /* one step per frame */
        left_lift = gait >= 0 ? 0 : 2;
        right_lift = gait >= 0 ? 2 : 0;
    }
    kso_fill_rect(c, 26, 62 + left_lift, 4, 4, true);
    kso_fill_rect(c, 34, 62 + right_lift, 4, 4, true);
}

static void draw_bed(kso_canvas_t *c, const kso_state_t *s, bool sleeping) {
    kso_vline(c, 4, 60, 32, true);
    kso_vline(c, 59, 65, 27, true);
    kso_hline(c, 7, 69, 50, true);
    kso_vline(c, 7, 69, 6, true);
    kso_vline(c, 56, 69, 6, true);
    kso_round_rect(c, 4, 74, 56, 17, 3, true);

    if (sleeping) {
        kso_round_rect(c, 8, 71, 14, 5, 2, true);
        kso_round_rect(c, 25, 71, 30, 5, 2, true);
        kso_hline(c, 29, 73, 22, true);
        return;
    }

    /* The bed base becomes a treadmill; the moving dashes follow its belt
     * on a quantized 100 ms beat. */
    kso_round_rect(c, 11, 77, 42, 11, 3, true);
    kso_fill_rect(c, 14, 80, 3, 5, true);
    kso_fill_rect(c, 47, 80, 3, 5, true);
    int shift = (kso_sin32(s->now_ms / 100u) + 127) / 32;
    for (int i = 0; i < 5; i++) {
        kso_hline(c, 18 + i * 6 + shift, 82, 3, true);
    }
}

static void face_eye(kso_canvas_t *c, int x, int y, bool closed, int look) {
    if (closed) {
        kso_hline(c, x, y + 4, 11, true);
        kso_px(c, x - 1, y + 3, true);
        kso_px(c, x + 11, y + 3, true);
        return;
    }
    kso_round_rect(c, x, y, 11, 10, 2, true);
    kso_fill_rect(c, x + 3 + look, y + 3, 4, 4, true);
}

static void activity_vine(kso_canvas_t *c, const kso_state_t *s, uint32_t idle_ms) {
    int cadence = s->wpm > 48u ? 48 : (int)s->wpm;
    if (idle_ms < 2000u) {
        int boost = (int)((2000u - idle_ms) / 100u);   /* quantized */
        if (boost > 16) boost = 16;
        cadence += boost;
    }
    int height = 6 + cadence * 42 / 64;
    const int base_y = 117;

    for (int i = 0; i <= height; i += 2) {
        int amplitude = 1 + i / 18;
        int sway = kso_sin32(s->now_ms / 200u + (uint32_t)i / 4u)
                 * amplitude / 127;
        int x = 32 + sway;
        int y = base_y - i;
        kso_px(c, x, y, true);
        if (i > 0 && i % 8 == 0) {
            int side = (i / 8) & 1 ? -1 : 1;
            int leaf_lift = kso_sin32(s->now_ms / 200u + (uint32_t)i / 4u + 4u) / 127;
            kso_line(c, x, y, x + side * 4, y - 2 + leaf_lift, true);
            kso_px(c, x + side * 2, y - 1, true);
        }
    }

    kso_hline(c, 24, 119, 16, true);
    kso_round_rect(c, 26, 120, 12, 6, 2, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle_ms = since_press(s);
    bool sleeping = idle_ms > PET_IDLE_MS;

    kso_draw_text_centered(c, 32, 3, "PIXEL PET", true);
    kso_hline(c, 4, 13, 56, true);

    if (sleeping) floating_zs(c, s);
    draw_robot(c, s, sleeping);
    draw_bed(c, s, sleeping);

    lock_star(c, 10, 62, (s->locks & KSO_LOCK_NUM) != 0u, s->now_ms);
    lock_star(c, 12, 95, (s->locks & KSO_LOCK_CAPS) != 0u, s->now_ms);
    lock_star(c, 52, 95, (s->locks & KSO_LOCK_SCROLL) != 0u, s->now_ms);
    lock_star(c, 54, 62, (s->locks & KSO_LOCK_CAPS_WORD) != 0u, s->now_ms);

    const char *key = s->last_key[0] ? s->last_key : (sleeping ? "DREAMING" : "READY");
    kso_round_rect(c, 4, 101, 56, 16, 3, true);
    kso_draw_marquee_centered(c, 6, 52, 105, key, s->now_ms, true);
    const char *mood = sleeping ? "SLEEP" : (s->wpm >= 60u ? "RUN FAST" : "RUN");
    kso_draw_text_centered(c, 32, 120, mood, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t idle_ms = since_press(s);
    bool sleeping = idle_ms > PET_IDLE_MS;
    char wpm_label[8] = {
        (char)('0' + (s->wpm / 100u) % 10u),
        (char)('0' + (s->wpm / 10u) % 10u),
        (char)('0' + s->wpm % 10u),
        ' ', 'W', 'P', 'M', '\0'
    };
    kso_draw_text_centered(c, 32, 3, wpm_label, true);
    kso_hline(c, 4, 13, 56, true);

    kso_round_rect(c, 5, 17, 54, 48, 8, true);
    bool blink = sleeping && (s->now_ms % 4000u) < 600u;
    int look = sleeping ? 0 : kso_sin32(s->now_ms / 200u + 8u) / 64;
    face_eye(c, 13, 31, blink, look);
    face_eye(c, 40, 31, blink, look);

    if (sleeping || s->wpm == 0u) {
        kso_hline(c, 24, 54, 16, true);
    } else if (s->wpm < 60u) {
        kso_hline(c, 26, 54, 12, true);
        kso_px(c, 24, 53, true);
        kso_px(c, 23, 52, true);
        kso_px(c, 39, 53, true);
        kso_px(c, 40, 52, true);
    } else {
        kso_fill_round_rect(c, 23, 49, 18, 11, 4, true);
        kso_hline(c, 27, 51, 10, false);
    }

    activity_vine(c, s, idle_ms);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
