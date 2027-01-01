// Animation: balanced
/*
 * PoC 55 — "Chainsword" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: about 10 fps while active, 2 fps after 10 s idle, and sleep
 * after 60 s. All motion is derived from now_ms, WPM and last_press_ms; no
 * simulation state is retained. This is an original geometric homage with
 * no copied sprites, logos, character designs, or trade dress.
 *
 * Motion: ease-out on the spark throw and rev surge; ease-in on the spark
 * and exhaust fades; Bayer dither for all fade-outs. HERO: the press burst
 * — tip flash (100 ms) then ballistic sparks on eased arcs with integer
 * gravity. SUPPORT: exhaust puffs stagger 100 ms apart (400 ms cap) and
 * outlive the sparks (follow-through); the REV surge decays on an eased
 * 1400 ms curve. TEXTURE: tooth scroll and sprocket spin are continuous
 * loops (linear per spec). Anticipation: the chain catches for one frame
 * (100 ms) on the press before surging. Beat durations are multiples of
 * 100 ms.
 *
 * Left:  a stubby upright chainsword with a pointed blade, a scrolling tooth
 *        strip, a vented motor housing, an angular guard and a ribbed grip.
 *        Tooth speed rises with WPM. Presses throw sparks from the tip and
 *        puff exhaust from the motor port.
 * Right: a motor close-up with a toothed drive wheel and three rotating
 *        spokes, cooling slits, press-driven exhaust, and a REV level bar.
 */
#include "oled_canvas.h"

#define CS_SPARK_MS     700u
#define CS_EXHAUST_MS   1200u
#define CS_PUFF_MS      700u
#define CS_TOOTH_Y      27
#define CS_TOOTH_SPAN   28u

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) --------------------
 * Easing helpers on the integer sine, 4x4 Bayer dither for 1-bit fades.
 * All beat durations are multiples of 100 ms (one frame at 10 fps).
 * -------------------------------------------------------------------- */

/* 4x4 Bayer matrix: simulated opacity 0..16 on a 1-bit panel. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* True when pixel (x, y) lights at the given dither opacity (0..16). */
static bool bayer_lit(int x, int y, int opacity) {
    if (opacity <= 0) return false;
    if (opacity >= 16) return true;
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Ease-out (decelerate into rest): t in [0, 256] -> [0, 256]. */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Ease-in (accelerate away): for exits and fade-outs. */
static int ease_in(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 256 - ease_out(256 - t);
}

/* Original 8x8 spark flash, row-major and MSB-first. */
static const uint8_t CS_SPARK_MASK[8] = {
    0x18u, 0x18u, 0x24u, 0x7Eu, 0x7Eu, 0x24u, 0x18u, 0x18u
};

/* Original 8x8 hollow exhaust puff, row-major and MSB-first. */
static const uint8_t CS_PUFF_MASK[8] = {
    0x3Cu, 0x42u, 0x81u, 0x81u, 0x81u, 0x81u, 0x42u, 0x3Cu
};

/* Repeating lateral offsets give the scrolling strip its chunky tooth shape. */
static const uint8_t CS_TOOTH_OFFSET[4] = { 0u, 1u, 2u, 1u };

static uint32_t cs_hash(uint32_t i, uint32_t seed) {
    return (i * 2654435761u + seed * 2246822519u + 97u) >> 24;
}

/* One motor step takes 120 ms at rest and shortens to 28 ms at high WPM. */
static uint32_t cs_step_ms(uint8_t wpm) {
    if (wpm >= 92u) return 28u;
    return 120u - (uint32_t)wpm;
}

/* Rev level 0..8: WPM sets the baseline and a recent press adds a surge.
 * The surge decays on an ease-out curve; lag_ms samples it late so trailing
 * layers can settle one frame after the hero (follow-through). */
static int cs_rev_level(const kso_state_t *s, uint32_t lag_ms) {
    int level = (int)(s->wpm / 18u);
    uint32_t age = s->now_ms - s->last_press_ms - lag_ms;
    if (s->last_press_ms != 0u && age < 1400u) {
        level += 1 + ease_out((int)((1400u - age) * 256u / 1400u)) / 128;
    }
    if (level > 8) level = 8;
    return level;
}

/* Unsigned 0..255 decimal, using only four bytes of stack. */
static void cs_draw_u8(kso_canvas_t *c, int x, int y, uint8_t value) {
    char buf[4];
    int i = 3;
    buf[i] = '\0';
    if (value == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (value != 0u && i > 0) {
        buf[--i] = (char)('0' + value % 10u);
        value /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* A press produces ten deterministic ballistic sparks and a brief tip flash.
 * Ease-out throw: sparks fly fast off the tip, then decelerate against
 * integer gravity — a ballistic arc, not a linear radial. The last 200 ms
 * fade through the Bayer matrix instead of a hard blink. */
static void cs_sparks(kso_canvas_t *c, int tip_x, int tip_y,
                      uint32_t age, uint32_t seed) {
    if (age >= CS_SPARK_MS) return;
    if (age < 100u) {
        kso_blit_mask(c, tip_x - 4, tip_y - 4, 8, 8, CS_SPARK_MASK, true);
    }
    int opacity = 16;
    if (age >= 500u) {
        opacity = 16 - ease_in((int)((age - 500u) * 256u / 200u)) * 16 / 256;
    }
    for (int i = 0; i < 10; i++) {
        uint32_t h = cs_hash((uint32_t)i, seed);
        uint32_t phase = 8u + (h & 15u);       /* upward semicircle */
        uint32_t speed = 18u + ((h >> 3) & 15u);
        int dist = ease_out((int)(age * 256u / CS_SPARK_MS)) * (int)speed / 256;
        int x = tip_x + kso_sin32(phase) * dist / 127;
        int y = tip_y + kso_sin32(phase + 8u) * dist / 127;
        y += (int)(age * age / 18000u);        /* integer gravity */
        if (!bayer_lit(x, y, opacity)) continue;
        kso_px(c, x, y, true);
        if (age < 400u) {
            kso_px(c, x + 1, y, true);
            kso_px(c, x, y + 1, true);
            kso_px(c, x + 1, y + 1, true);
        }
    }
}

/* Four staggered hollow puffs rise, wobble and Bayer-fade out after a press.
 * Support stagger: puffs leave the port 100 ms apart (400 ms cap) and each
 * fades per-pixel through the Bayer matrix over its last 200 ms. */
static void cs_exhaust(kso_canvas_t *c, int origin_x, int origin_y, int direction,
                       uint32_t age, uint32_t seed) {
    if (age >= CS_EXHAUST_MS) return;
    for (int i = 0; i < 4; i++) {
        uint32_t start = (uint32_t)i * 100u;
        uint32_t t;
        uint32_t h;
        int x;
        int y;
        int opacity = 16;
        if (age < start) continue;
        t = age - start;
        if (t >= CS_PUFF_MS) continue;
        if (t >= 500u) {
            opacity = 16 - ease_in((int)((t - 500u) * 256u / 200u)) * 16 / 256;
        }
        h = cs_hash((uint32_t)i, seed);
        x = origin_x + direction * (1 + (int)(t / 250u) + (int)(h & 1u));
        y = origin_y - (int)(t / 45u) - i * 2;
        x += kso_sin32(age / 160u + (uint32_t)i * 7u + (seed & 7u)) * 2 / 127;
        if (t < 100u) {
            if (bayer_lit(x, y, opacity)) kso_fill_circle(c, x, y, 1, true);
        } else {
            for (int r = 0; r < 8; r++) {
                for (int col = 0; col < 8; col++) {
                    if ((CS_PUFF_MASK[r] & (uint8_t)(0x80u >> col)) == 0) continue;
                    int px = x - 4 + col;
                    int py = y - 4 + r;
                    if (bayer_lit(px, py, opacity)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

/* Teeth move down the right blade edge through a 28-pixel repeating strip. */
static void cs_teeth(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    uint32_t scroll;
    if (s->last_press_ms != 0u && age < 100u) {
        /* Anticipation: the chain catches for one frame on the press before
         * the rev surge carries it — a counter-move, not a jump. */
        scroll = (s->last_press_ms / cs_step_ms(s->wpm)) % CS_TOOTH_SPAN;
    } else {
        scroll = (s->now_ms / cs_step_ms(s->wpm)) % CS_TOOTH_SPAN;
    }
    kso_vline(c, 41, 26, 32, true);
    kso_vline(c, 48, 27, 30, true);
    for (int i = 0; i < 7; i++) {
        uint32_t pos = ((uint32_t)i * 4u + scroll) % CS_TOOTH_SPAN;
        uint32_t pattern = (pos >> 2) & 3u;
        int x = 42 + (int)CS_TOOTH_OFFSET[pattern];
        int y = CS_TOOTH_Y + (int)pos;
        kso_px(c, x, y, true);
        kso_px(c, x + 1, y + 1, true);
        kso_px(c, x + 2, y + 2, true);
        kso_px(c, x + 1, y + 3, true);
    }
}

/* Close-up sprocket: twelve teeth, three spokes and a hollow hub. */
static void cs_sprocket(kso_canvas_t *c, const kso_state_t *s) {
    const int cx = 32;
    const int cy = 43;
    uint32_t spin = s->now_ms / cs_step_ms(s->wpm) + 5u;
    kso_fill_circle(c, cx, cy, 22, true);
    kso_fill_circle(c, cx, cy, 19, false);
    for (int i = 0; i < 12; i++) {
        uint32_t phase = spin + ((uint32_t)i * 8u) / 3u;
        int x = cx + kso_sin32(phase) * 24 / 127;
        int y = cy + kso_sin32(phase + 8u) * 24 / 127;
        kso_fill_rect(c, x - 1, y - 1, 2, 2, true);
    }
    for (int i = 0; i < 3; i++) {
        uint32_t phase = spin + (uint32_t)i * 11u;
        int dx = kso_sin32(phase) * 17 / 127;
        int dy = kso_sin32(phase + 8u) * 17 / 127;
        kso_line(c, cx, cy, cx + dx, cy + dy, true);
        kso_fill_circle(c, cx + dx, cy + dy, 2, true);
    }
    kso_fill_circle(c, cx, cy, 4, true);
    kso_fill_circle(c, cx, cy, 2, false);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    kso_draw_text_centered(c, 32, 2, "CHAIN", true);

    /* Pointed, stubby blade with an inset fuller and cross marks. */
    kso_line(c, 31, 15, 20, 26, true);
    kso_line(c, 20, 26, 17, 57, true);
    kso_line(c, 17, 57, 40, 57, true);
    kso_line(c, 40, 57, 40, 26, true);
    kso_line(c, 40, 26, 31, 15, true);
    kso_line(c, 27, 25, 25, 52, true);
    kso_line(c, 34, 25, 35, 52, true);
    kso_hline(c, 27, 35, 7, true);
    kso_hline(c, 26, 45, 8, true);
    cs_teeth(c, s);

    /* Neck, vented motor housing and left-facing exhaust port. */
    kso_fill_rect(c, 24, 57, 14, 7, true);
    kso_round_rect(c, 12, 61, 40, 27, 5, true);
    kso_hline(c, 17, 63, 30, true);
    for (int i = 0; i < 5; i++) {
        kso_fill_rect(c, 18 + i * 6, 68, 2, 11, true);
    }
    kso_hline(c, 17, 83, 30, true);
    kso_fill_rect(c, 8, 69, 5, 8, true);
    kso_fill_rect(c, 9, 71, 2, 4, false);

    /* Angular guard, ribbed grip and broad pommel. */
    kso_fill_round_rect(c, 9, 88, 46, 5, 2, true);
    kso_line(c, 10, 91, 5, 95, true);
    kso_line(c, 54, 91, 59, 95, true);
    kso_round_rect(c, 23, 93, 18, 20, 3, true);
    for (int y = 97; y <= 109; y += 4) kso_hline(c, 25, y, 14, true);
    kso_fill_round_rect(c, 20, 113, 24, 5, 2, true);

    if (s->last_press_ms != 0u) {
        if (age < CS_EXHAUST_MS) cs_exhaust(c, 8, 72, -1, age, s->last_press_ms);
        if (age < CS_SPARK_MS) cs_sparks(c, 31, 15, age, s->last_press_ms);
    }
    kso_draw_text(c, 2, 120, "WPM", true);
    cs_draw_u8(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    int level = cs_rev_level(s, 0u);
    kso_draw_text_centered(c, 32, 2, "MOTOR", true);
    kso_round_rect(c, 3, 13, 58, 78, 7, true);
    kso_fill_rect(c, 6, 16, 2, 2, true);
    kso_fill_rect(c, 56, 16, 2, 2, true);
    cs_sprocket(c, s);

    /* Cooling fins flank the wheel; three horizontal slits sit below it. */
    for (int i = 0; i < 4; i++) {
        kso_hline(c, 6, 26 + i * 8, 4, true);
        kso_hline(c, 54, 26 + i * 8, 4, true);
    }
    for (int i = 0; i < 3; i++) {
        kso_fill_rect(c, 10, 73 + i * 6, 30, 2, true);
    }
    kso_fill_rect(c, 50, 72, 9, 9, true);
    kso_fill_rect(c, 52, 74, 5, 5, false);

    kso_draw_text(c, 2, 100, "REV", true);
    kso_rect(c, 22, 98, 41, 11, true);
    for (int i = 0; i < 8; i++) {
        if (i < level) kso_fill_rect(c, 24 + i * 5, 100, 3, 7, true);
    }
    if (s->last_press_ms != 0u && age < CS_EXHAUST_MS) {
        cs_exhaust(c, 58, 72, 1, age, s->last_press_ms + 31u);
    }
    kso_draw_text(c, 2, 120, "WPM", true);
    cs_draw_u8(c, 26, 120, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
