// Animation: balanced
/*
 * PoC 965 — "Health HUD" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active. Health is a pure function of the
 * state snapshot and now_ms — cumulative presses chip away half-hearts, a
 * recent press burst adds extra damage with a blinking flash border, and
 * hearts regrow one half-heart every 6 s.
 *
 * Left:  row of ten heart icons (full / half / empty), a large cracked heart
 *        whose cracks scale with damage, damage readout, orbiting damage
 *        sparks and a regrow progress bar.
 * Right: armor shield row, hunger drumstick row, absorption hearts, a large
 *        drumstick with sparks, HP/DMG counters, same flash border and bar.
 *
 * Motion: a staggered damage wave blinks one icon per 100 ms frame across the
 * rows after a press, an ease-out impact ring bursts from the big heart /
 * drumstick on a fresh press, the freshly regrown half-heart pops with
 * ease-out-back, and the flash border blinks on a 100 ms-quantized 200 ms
 * cycle. Sparks keep their sine orbits (ambient layer).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define HT_HEAL_MS 6000u

/* Original 5x5 masks, row-major, MSB = leftmost pixel. */
static const uint8_t HT_HEART_OUT[5]  = {0x50, 0x88, 0x88, 0x50, 0x20};
static const uint8_t HT_HEART_FILL[5] = {0x50, 0xF8, 0xF8, 0x50, 0x20};
static const uint8_t HT_HEART_HALF[5] = {0x40, 0xC0, 0xC0, 0x40, 0x00};
static const uint8_t HT_SHIELD_FILL[5] = {0xF8, 0x88, 0xF8, 0x70, 0x20};
static const uint8_t HT_SHIELD_OUT[5]  = {0xF8, 0x88, 0x88, 0x50, 0x20};
static const uint8_t HT_DRUM_FILL[5] = {0x70, 0xF8, 0x70, 0x20, 0x40};
static const uint8_t HT_DRUM_OUT[5]  = {0x70, 0x88, 0x70, 0x20, 0x40};

typedef struct {
    uint32_t hp;        /* remaining half-hearts, 0..20 */
    uint32_t dmg;       /* lost half-hearts */
    uint32_t recent;    /* ms since the last press (wrap-safe) */
    bool flash;         /* damage flash border active this frame */
    uint32_t heal_frac; /* 0..999 progress inside the current regrow tick */
} ht_model_t;

static ht_model_t ht_model_of(const kso_state_t *s) {
    ht_model_t m;
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t dmg = total / 8u + (uint32_t)s->wpm / 24u;
    uint32_t recent = s->now_ms - s->last_press_ms; /* wrap-safe */
    if (recent < 1500u) dmg += 2u;
    if (dmg > 20u) dmg = 20u;
    uint32_t hp = 20u - dmg + s->now_ms / HT_HEAL_MS;
    if (hp > 20u) hp = 20u;
    m.dmg = dmg;
    m.hp = hp;
    m.recent = recent;
    m.flash = recent < 900u && ((s->now_ms / 200u) & 1u) == 0u;
    m.heal_frac = (s->now_ms % HT_HEAL_MS) * 1000u / HT_HEAL_MS;
    return m;
}

static void ht_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* half: 0 empty, 1 half, 2 full. */
static void ht_heart(kso_canvas_t *c, int x, int y, uint32_t half) {
    kso_blit_mask(c, x, y, 5, 5, HT_HEART_OUT, true);
    if (half >= 2u) kso_blit_mask(c, x, y, 5, 5, HT_HEART_FILL, true);
    else if (half == 1u) kso_blit_mask(c, x, y, 5, 5, HT_HEART_HALF, true);
}

/* Large 4x heart with cracks carved in, count scaling with damage. */
static void ht_big_heart(kso_canvas_t *c, int cx, int cy, uint32_t dmg) {
    const int sc = 4;
    int x0 = cx - 2 * sc, y0 = cy - 2 * sc;
    for (int j = 0; j < 5; j++) {
        for (int i = 0; i < 5; i++) {
            if (HT_HEART_FILL[j] & (uint8_t)(0x80u >> i)) {
                kso_fill_rect(c, x0 + i * sc, y0 + j * sc, sc, sc, true);
            }
        }
    }
    int cracks = (int)(dmg / 3u);
    if (cracks > 6) cracks = 6;
    for (int k = 0; k < cracks; k++) {
        int x = cx + kso_sin32((uint32_t)k * 7u + 3u) * (2 * sc) / 127;
        int y = y0 + (k + 1) * (5 * sc) / 8;
        kso_line(c, x, y0, x + 2, y, false);
        kso_px(c, x, y0 + 2, false);
    }
    kso_rect(c, x0 - 2, y0 - 2, 5 * sc + 4, 5 * sc + 4, true);
}

/* Eight sparks orbiting a point; pure function of now_ms. */
static void ht_sparks(kso_canvas_t *c, const kso_state_t *s, int cx, int cy, int r) {
    for (int i = 0; i < 8; i++) {
        uint32_t ph = s->now_ms / 90u + (uint32_t)i * 4u;
        int x = cx + kso_sin32(ph) * r / 127;
        int y = cy + kso_sin32(ph + 8u) * r / 127;
        kso_px(c, x, y, true);
        if ((i & 1) == 0) kso_px(c, x + 1, y, true);
    }
}

/* One-pixel ring; unlike a fill_circle pair it never erases the interior. */
static void ht_ring(kso_canvas_t *c, int cx, int cy, int r) {
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= r * r && d2 > (r - 1) * (r - 1)) kso_px(c, cx + dx, cy + dy, true);
        }
    }
}

/* Shared chrome on both halves: flash border + regrow bar. */
static void ht_chrome(kso_canvas_t *c, const ht_model_t *m) {
    if (m->flash) {
        kso_rect(c, 0, 0, 64, 128, true);
        kso_rect(c, 1, 1, 62, 126, true);
    }
    kso_draw_text(c, 2, 116, "REGROW", true);
    kso_rect(c, 44, 116, 18, 9, true);
    kso_fill_rect(c, 45, 117, (int)(m->heal_frac * 16u / 1000u), 7, true);
}

static void ht_render_left(kso_canvas_t *c, const kso_state_t *s) {
    ht_model_t m = ht_model_of(s);
    kso_draw_text(c, 2, 0, "HP", true);
    ht_draw_u32(c, 16, 0, m.hp);
    kso_draw_text(c, 28, 0, "/20", true);
    /* Stagger: damage wave blinks one heart per 100 ms frame after a press. */
    int wave = m.recent < 1000u ? (int)(m.recent / 100u) : -1;
    for (int i = 0; i < 10; i++) {
        uint32_t base = (uint32_t)i * 2u;
        uint32_t half = m.hp > base ? m.hp - base : 0u;
        if (half > 2u) half = 2u;
        int hx = 1 + i * 6;
        ht_heart(c, hx, 10, half);
        if (i == wave) kso_blit_mask(c, hx, 10, 5, 5, HT_HEART_FILL, false);
    }
    /* Follow-through: the freshly regrown half-heart pops (ease-out-back). */
    uint32_t heal_age = s->now_ms % HT_HEAL_MS;
    if (m.hp > 0u && m.hp < 20u && heal_age < 300u) {
        int p = kmo_ease_out_back(heal_age, 300u);
        int e = p * 2 / 1000;
        int ri = (int)((m.hp - 1u) / 2u);
        kso_rect(c, ri * 6 - e, 9 - e, 7 + 2 * e, 7 + 2 * e, true);
    }
    ht_big_heart(c, 32, 52, m.dmg);
    /* Impact: eased ring bursts out of the big heart on a fresh press. */
    if (m.recent < 500u) {
        int p = kmo_ease_out(m.recent, 500u);
        ht_ring(c, 32, 52, 12 + p * 8 / 1000);
    }
    ht_sparks(c, s, 32, 52, 16);
    kso_draw_text(c, 2, 84, "DMG", true);
    ht_draw_u32(c, 26, 84, m.dmg);
    if (m.hp <= 6u && ((s->now_ms / 200u) & 1u) == 0u) {
        kso_draw_text_centered(c, 32, 96, "LOW HP!", true);
    }
    ht_chrome(c, &m);
}

static void ht_render_right(kso_canvas_t *c, const kso_state_t *s) {
    ht_model_t m = ht_model_of(s);
    uint32_t half_dmg = m.dmg / 2u;
    if (half_dmg > 10u) half_dmg = 10u;
    uint32_t armor = 10u - half_dmg;
    uint32_t absorb = (uint32_t)s->wpm / 22u;
    if (absorb > 4u) absorb = 4u;

    /* Stagger: same 100 ms damage wave across the armor and food rows. */
    int wave = m.recent < 1000u ? (int)(m.recent / 100u) : -1;
    kso_draw_text(c, 2, 0, "ARMOR", true);
    for (int i = 0; i < 10; i++) {
        int x = 1 + i * 6;
        kso_blit_mask(c, x, 8, 5, 5, HT_SHIELD_OUT, true);
        if ((uint32_t)i < armor) kso_blit_mask(c, x, 8, 5, 5, HT_SHIELD_FILL, true);
        if (i == wave) kso_blit_mask(c, x, 8, 5, 5, HT_SHIELD_FILL, false);
    }
    kso_draw_text(c, 2, 20, "FOOD", true);
    for (int i = 0; i < 10; i++) {
        int x = 1 + i * 6;
        kso_blit_mask(c, x, 28, 5, 5, HT_DRUM_OUT, true);
        if (m.hp > (uint32_t)i * 2u) kso_blit_mask(c, x, 28, 5, 5, HT_DRUM_FILL, true);
        if (i == wave) kso_blit_mask(c, x, 28, 5, 5, HT_DRUM_FILL, false);
    }
    kso_draw_text(c, 2, 40, "ABSORB", true);
    for (int i = 0; i < 4; i++) {
        ht_heart(c, 8 + i * 12, 48, (uint32_t)i < absorb ? 2u : 0u);
    }

    /* Large drumstick with orbiting sparks. */
    int x0 = 22, y0 = 72;
    for (int j = 0; j < 5; j++) {
        for (int i = 0; i < 5; i++) {
            if (HT_DRUM_FILL[j] & (uint8_t)(0x80u >> i)) {
                kso_fill_rect(c, x0 + i * 4, y0 + j * 4, 4, 4, true);
            }
        }
    }
    kso_rect(c, x0 - 2, y0 - 2, 24, 24, true);
    /* Impact: eased ring bursts out of the drumstick on a fresh press. */
    if (m.recent < 500u) {
        int p = kmo_ease_out(m.recent, 500u);
        ht_ring(c, 32, 82, 10 + p * 6 / 1000);
    }
    ht_sparks(c, s, 32, 82, 14);

    kso_draw_text(c, 2, 100, "HP", true);
    ht_draw_u32(c, 14, 100, m.hp);
    kso_draw_text(c, 26, 100, "/20", true);
    kso_draw_text(c, 2, 110, "DMG", true);
    ht_draw_u32(c, 26, 110, m.dmg);
    ht_chrome(c, &m);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) ht_render_left(c, s);
    else ht_render_right(c, s);
}
