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
 */
#include "oled_canvas.h"

#define PET_IDLE_MS 5000u

static uint32_t since_press(const kso_state_t *s) {
    return s->now_ms - s->last_press_ms;
}

/* Inactive locks leave a tiny seed; active locks bloom into a four-point star. */
static void lock_star(kso_canvas_t *c, int x, int y, bool active) {
    kso_px(c, x, y, true);
    if (!active) return;
    kso_hline(c, x - 2, y, 5, true);
    kso_vline(c, x, y - 2, 5, true);
    kso_px(c, x - 1, y - 1, true);
    kso_px(c, x + 1, y - 1, true);
    kso_px(c, x - 1, y + 1, true);
    kso_px(c, x + 1, y + 1, true);
}

static void floating_zs(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0; i < 3u; i++) {
        uint32_t h = i * 2654435761u + 97u;
        uint32_t speed = 260u + ((h >> 28) & 3u) * 60u;
        uint32_t rise = (now_ms / speed + i * 4u) % 10u;
        int x = 44 + (int)((h >> 24) % 8u)
              + kso_sin32(now_ms / 240u + i * 9u) / 64;
        int y = 45 - (int)rise * 3;
        kso_draw_text(c, x, y, "Z", true);
    }
}

/* Head + body + legs occupy a 20x24 core; antenna, arms and hat extend it. */
static void draw_robot(kso_canvas_t *c, const kso_state_t *s, bool sleeping) {
    uint32_t antenna_phase = s->now_ms / (sleeping ? 160u : 40u);
    int tip_x = 44 + kso_sin32(antenna_phase) / 64;
    int tip_y = 31 + kso_sin32(antenna_phase + 8u) / 127;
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
        int gait = kso_sin32(s->now_ms / 25u);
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

    /* The bed base becomes a treadmill; the moving dashes follow its belt. */
    kso_round_rect(c, 11, 77, 42, 11, 3, true);
    kso_fill_rect(c, 14, 80, 3, 5, true);
    kso_fill_rect(c, 47, 80, 3, 5, true);
    int shift = (kso_sin32(s->now_ms / 50u) + 127) / 32;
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
        cadence += (int)((2000u - idle_ms) / 125u);
    }
    int height = 6 + cadence * 42 / 64;
    const int base_y = 117;

    for (int i = 0; i <= height; i += 2) {
        int amplitude = 1 + i / 18;
        int sway = kso_sin32(s->now_ms / 180u + (uint32_t)i / 4u)
                 * amplitude / 127;
        int x = 32 + sway;
        int y = base_y - i;
        kso_px(c, x, y, true);
        if (i > 0 && i % 8 == 0) {
            int side = (i / 8) & 1 ? -1 : 1;
            int leaf_lift = kso_sin32(s->now_ms / 180u + (uint32_t)i / 4u + 4u) / 127;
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

    if (sleeping) floating_zs(c, s->now_ms);
    draw_robot(c, s, sleeping);
    draw_bed(c, s, sleeping);

    lock_star(c, 10, 62, (s->locks & KSO_LOCK_NUM) != 0u);
    lock_star(c, 12, 95, (s->locks & KSO_LOCK_CAPS) != 0u);
    lock_star(c, 52, 95, (s->locks & KSO_LOCK_SCROLL) != 0u);
    lock_star(c, 54, 62, (s->locks & KSO_LOCK_CAPS_WORD) != 0u);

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
    int look = sleeping ? 0 : kso_sin32(s->now_ms / 120u + 8u) / 64;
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
