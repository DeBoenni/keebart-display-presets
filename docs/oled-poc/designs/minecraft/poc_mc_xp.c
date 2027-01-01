// Animation: balanced
/*
 * PoC 966 — "XP & Enchanting" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode. Total key presses double as the XP level: the bright XP bar
 * fills with presses, a LEVEL UP banner and border blink while the level sits
 * in its top window, and orb particles float upward the whole time.
 *
 * Left:  floating orb particles, LEVEL and PRESSES readouts (level = total
 *        presses), blinking LEVEL UP banner and the XP bar along the bottom.
 * Right: enchanting-table readout with LVL 1..3 cost rows (the highlighted row
 *        follows the active layer), a 2x-scaled lapis icon with orbiting
 *        sparkles, the lapis count and a mini XP bar.
 *
 * Motion: the LEVEL UP banner drops in with an ease-out-back pop (slide +
 * overshooting underline) on each press inside the level-up window, the
 * selected enchant row's cost pips chase one step per 100 ms, and the border
 * blink is quantized to a 200 ms cycle. Orbs and sparkles keep their sine
 * drift (ambient); the XP bars stay linear on purpose — they report progress.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* Original 5x5 lapis diamond and 3x3 orb masks, MSB = leftmost pixel. */
static const uint8_t XP_LAPIS[5] = {0x20, 0x50, 0xF8, 0x50, 0x20};
static const uint8_t XP_ORB[3] = {0x40, 0xE0, 0x40};

typedef struct {
    uint32_t total;   /* left + right presses */
    uint32_t level;   /* level = total presses */
    uint32_t pct;     /* XP bar fill 0..99 */
    uint32_t lapis;   /* lapis count */
    uint32_t sel;     /* highlighted enchant row 0..2 */
    uint32_t recent;  /* ms since the last press (wrap-safe) */
    bool window;      /* inside the 5-press level-up window */
    bool levelup;     /* level-up border blink active this frame */
} xp_model_t;

static xp_model_t xp_model_of(const kso_state_t *s) {
    xp_model_t m;
    m.total = s->left_presses + s->right_presses;
    m.level = m.total;
    m.pct = (m.total * 7u) % 100u;
    m.lapis = m.total % 64u;
    m.sel = s->layer % 3u;
    m.recent = s->now_ms - s->last_press_ms; /* wrap-safe */
    m.window = (m.total % 25u) >= 20u;
    m.levelup = m.window && ((s->now_ms / 200u) & 1u) == 0u;
    return m;
}

static void xp_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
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

/* Twelve orbs rising with a sine wobble; pure function of now_ms. */
static void xp_orbs(kso_canvas_t *c, const kso_state_t *s) {
    for (int i = 0; i < 12; i++) {
        uint32_t ph = s->now_ms / 50u + (uint32_t)i * 29u;
        int y = 100 - (int)(ph % 88u);
        int x = 6 + (int)(((uint32_t)i * 13u) % 52u)
              + kso_sin32(s->now_ms / 300u + (uint32_t)i * 5u) * 4 / 127;
        kso_blit_mask(c, x, y, 3, 3, XP_ORB, true);
    }
}

static void xp_bar(kso_canvas_t *c, int y, int h, uint32_t pct) {
    kso_rect(c, 1, y, 62, h, true);
    kso_fill_rect(c, 2, y + 1, (int)(pct * 60u / 100u), h - 2, true);
}

static void xp_render_left(kso_canvas_t *c, const kso_state_t *s) {
    xp_model_t m = xp_model_of(s);
    kso_draw_text(c, 2, 0, "XP", true);
    xp_draw_u32(c, 20, 0, m.pct);
    kso_draw_text(c, 32, 0, "%", true);
    xp_orbs(c, s);
    /* Level-up banner lands with an ease-out-back pop on each press. */
    if (m.window) {
        int p = kmo_ease_out_back(m.recent, 400u);
        int yo = (1000 - p) * 6 / 1000; /* slides down from above */
        kso_draw_text_centered(c, 32, 30 - yo, "LEVEL UP!", true);
        int hw = p * 24 / 1000;         /* underline overshoots, then settles */
        kso_hline(c, 32 - hw, 38, 2 * hw + 1, true);
    }
    if (m.levelup) kso_rect(c, 0, 0, 64, 128, true);
    kso_draw_text_centered(c, 32, 46, "LEVEL", true);
    kso_draw_text(c, 2, 60, "LVL", true);
    xp_draw_u32(c, 26, 60, m.level);
    kso_draw_text(c, 2, 70, "PRESSES", true);
    xp_draw_u32(c, 50, 70, m.total);
    xp_bar(c, 112, 10, m.pct);
    kso_draw_text_centered(c, 32, 124, "XP BAR", true);
}

static void xp_render_right(kso_canvas_t *c, const kso_state_t *s) {
    xp_model_t m = xp_model_of(s);
    kso_draw_text_centered(c, 32, 2, "ENCHANT", true);

    /* Three enchanting-cost rows; the active layer picks the highlighted one. */
    for (int r = 0; r < 3; r++) {
        int y = 14 + r * 16;
        bool sel = (uint32_t)r == m.sel;
        if (sel) kso_fill_rect(c, 1, y, 62, 13, true);
        kso_rect(c, 1, y, 62, 13, true);
        char lbl[6];
        lbl[0] = 'L'; lbl[1] = 'V'; lbl[2] = 'L'; lbl[3] = ' ';
        lbl[4] = (char)('1' + r); lbl[5] = '\0';
        kso_draw_text(c, 5, y + 3, lbl, !sel);
        /* Stagger: the selected row's cost pips chase one step per 100 ms. */
        int chase = (int)((s->now_ms / 100u) % 3u);
        for (int p = 0; p < 3; p++) {
            int px = 46 + p * 5;
            bool fill = p <= r;
            if (sel && p == chase) fill = !fill;
            if (fill) kso_fill_rect(c, px, y + 4, 4, 4, !sel);
            else kso_rect(c, px, y + 4, 4, 4, !sel);
        }
    }

    /* 2x-scaled lapis icon with orbiting sparkles. */
    int gx = 32 - 5, gy = 78;
    kso_rect(c, gx - 2, gy - 2, 14, 14, true);
    for (int j = 0; j < 5; j++) {
        for (int i = 0; i < 5; i++) {
            if (XP_LAPIS[j] & (uint8_t)(0x80u >> i)) {
                kso_fill_rect(c, gx + i * 2, gy + j * 2, 2, 2, true);
            }
        }
    }
    for (int i = 0; i < 6; i++) {
        uint32_t ph = s->now_ms / 110u + (uint32_t)i * 5u;
        int x = 32 + kso_sin32(ph) * 11 / 127;
        int y = 85 + kso_sin32(ph + 8u) * 11 / 127;
        kso_px(c, x, y, true);
    }

    kso_draw_text(c, 2, 100, "LAPIS", true);
    xp_draw_u32(c, 40, 100, m.lapis);
    if (m.levelup) kso_rect(c, 0, 0, 64, 128, true);
    xp_bar(c, 114, 9, m.pct);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) xp_render_left(c, s);
    else xp_render_right(c, s);
}
