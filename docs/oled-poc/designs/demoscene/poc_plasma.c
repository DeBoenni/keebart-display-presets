// Animation: always
/*
 * PoC — "Plasma Field" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: the whole frame is a pure function of now_ms, so any redraw
 * cadence the host picks shows the same flowing field. Every pixel sums three
 * interference waves from the 32-step integer sine table:
 *
 *     v = sin(x*2 + t) + sin(y*2 - t/2) + sin(x + y + t/3),   t = now_ms/100
 *
 * A pixel lights where v passes a threshold that a 4x4 Bayer ordered-dither
 * table (indexed by x&3, y&3) perturbs locally, which breaks the smooth
 * field into animated 1-bit texture instead of hard blobs. No statics, no
 * heap: the same (state, now_ms) always renders the same frame.
 *
 * Left:  plasma that densifies while you type (recent keys pull the
 *        threshold down) + centered PLASMA text on an inverted band.
 * Right: plasma that flows faster at high wpm + 1 px frame border +
 *        WPM digits on a lit chip.
 *
 * Motion: the field clock is quantized to 100 ms (one phase step per
 * frame; the right half scales 1..4 steps per frame with WPM). This design
 * already had Bayer dithering — kept and extended. Hero: the flowing
 * field. Support: title band, WPM chip (telemetry — exact). Texture: the
 * field itself; the three waves at different speeds are the motion layers.
 * Anticipation: for the first 100 ms after a keypress the threshold pulls
 * UP (+12, the field thins — a counter-move inhale) before densifying.
 * Follow-through: the typing heat now decays with an ease-out curve over
 * 3000 ms (kmo_ease_out_long) instead of 300 ms steps, so the field thins
 * out gently after typing stops. Restraint: no extra effects on top of
 * the field.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

/* Classic 4x4 Bayer matrix, row-major; entry b biases the threshold by
 * (b*8 - 60): -60..60 in steps of 8 across each 16-pixel dither tile. */
static const int8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5,
};

/*
 * The full 64x128 field. thresh near 0 lights roughly half the canvas;
 * negative thresh lights more. All phases wrap mod 32 inside kso_sin32,
 * and uint32_t wraparound keeps those phases correct at any uptime, so
 * the uint math stays well defined for any now_ms.
 */
static void draw_plasma(kso_canvas_t *c, uint32_t t, int thresh) {
    uint32_t t2 = t / 2u;      /* the y wave walks at half speed */
    uint32_t t3 = t / 3u;      /* the diagonal wave at a third */
    for (int y = 0; y < (int)KSO_HEIGHT; y++) {
        int sy = kso_sin32((uint32_t)(y * 2) - t2);
        for (int x = 0; x < (int)KSO_WIDTH; x++) {
            int v = kso_sin32((uint32_t)(x * 2) + t)
                  + sy
                  + kso_sin32((uint32_t)(x + y) + t3);
            int bias = (int)BAYER4[((y & 3) << 2) | (x & 3)] * 8 - 60;
            if (v > thresh + bias) kso_px(c, x, y, true);
        }
    }
}

/* Typing heat 0..9: current wpm plus how recently the last key went down.
 * The recency term now decays with an ease-out curve over 3000 ms
 * (follow-through) instead of 300 ms steps. Wrap-safe: subtracts only when
 * now_ms has actually passed last_press_ms. */
static int typing_heat(const kso_state_t *s) {
    int e = (int)s->wpm / 14;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms) {
        uint32_t since = s->now_ms - s->last_press_ms;
        if (since < 3000u) {
            e += 9 * (1000 - kmo_ease_out_long(since, 3000u)) / 1000;
        }
    }
    if (e > 9) e = 9;
    return e;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    /* Heat pulls the threshold down: the field densifies while typing and
     * thins back out as the keys go quiet. Anticipation: for the first
     * 100 ms after a press the threshold pulls up (+12) — an inhale
     * before the bloom. */
    int thresh = -typing_heat(s) * 12;
    if (s->last_press_ms != 0u && s->now_ms >= s->last_press_ms &&
        s->now_ms - s->last_press_ms < 100u) {
        thresh += 12;
    }
    draw_plasma(c, s->now_ms / 100u, thresh);

    /* Full-width inverted band with the title, dead center of the half. */
    kso_fill_rect(c, 0, 57, (int)KSO_WIDTH, 13, true);
    kso_draw_text_centered(c, 32, 60, "PLASMA", false);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    /* Higher wpm scales the clock: the field flows up to 4x faster,
     * in whole phase steps per 100 ms frame (quantized). */
    uint32_t hot = s->wpm;
    if (hot > 96u) hot = 96u;            /* clamp before scaling */
    uint32_t t = (s->now_ms / 100u) * (1u + hot / 32u);
    draw_plasma(c, t, 0);

    kso_rect(c, 0, 0, (int)KSO_WIDTH, (int)KSO_HEIGHT, true);  /* 1 px frame */

    /* WPM digits on a lit chip so they stay legible over the field. */
    char n[8] = "WPM 000";
    n[4] = (char)('0' + (s->wpm / 100u) % 10u);
    n[5] = (char)('0' + (s->wpm / 10u) % 10u);
    n[6] = (char)('0' + s->wpm % 10u);
    kso_fill_rect(c, 4, 4, 56, 11, true);
    kso_draw_text_centered(c, 32, 6, n, false);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
