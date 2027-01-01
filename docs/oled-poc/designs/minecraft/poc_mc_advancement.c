// Animation: balanced
/*
 * PoC 976 — "Advancement Toast"
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. A toast card
 * slides in from the top every 8 s with an icon and a title from a hashed
 * list; a keypress within the last 2.6 s replays the latest toast instead.
 *
 * Left:  the sliding toast card over a twinkling starfield, a 3x-scaled icon
 *        with the title below it, and L/R key counters in the footer.
 * Right: the toast queue with the current entry inverted, plus a progress
 *        bar to the next toast (a REPLAY bar during a keypress replay).
 *
 * Motion: the card slides in with ease-out-back (visible ~4 px overshoot pop)
 * and exits with ease-in (gentle start, fast launch); the card's divider and
 * ADVANCE! banner reveal staggered 100 ms apart after the card lands; the big
 * icon dips 2 px in the 100 ms before each toast (anticipation) and takes a
 * bumped ease-out settle starting 100 ms after the card lands (follow-through).
 * The queue progress bar stays linear — it is a progress indicator.
 * The starfield twinkle is a Bayer-dithered density fade (KMO_BAYER4 via
 * kmo_dither_px) instead of a hard on/off blink: each star's dither density
 * ramps 16->0->16 on its own 100 ms-quantized phase (ambient texture layer).
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define AD_PERIOD 8000u
#define AD_COUNT 10u
#define AD_SLIDE 700u
#define AD_HOLD_END 7000u
#define AD_OUT_END 7700u
#define AD_REPLAY_MS 2600u

static const char *const AD_TITLES[AD_COUNT] = {
    "STONE!", "HOT!!", "WOOD", "COAL", "IRON",
    "GOLD", "DIA!", "NETHER", "ENDER", "PORTAL"
};

/* Original 8x8 geometric icons, row-major, MSB = leftmost pixel. */
static const uint8_t AD_ICONS[AD_COUNT][8] = {
    {0xFF, 0xC3, 0x99, 0x81, 0xA5, 0x81, 0x99, 0xFF}, /* stone block */
    {0x10, 0x38, 0x7C, 0x7C, 0x7C, 0x38, 0x38, 0x10}, /* flame       */
    {0x3C, 0x7E, 0x42, 0x5A, 0x5A, 0x42, 0x7E, 0x3C}, /* log end     */
    {0x00, 0x18, 0x3C, 0x7E, 0x7E, 0x3C, 0x18, 0x00}, /* coal lump   */
    {0x00, 0x3C, 0x7E, 0xFF, 0xFF, 0x7E, 0x3C, 0x00}, /* iron ingot  */
    {0x00, 0x00, 0x18, 0x3C, 0x3C, 0x18, 0x00, 0x00}, /* gold nugget */
    {0x18, 0x3C, 0x7E, 0xFF, 0x7E, 0x3C, 0x18, 0x00}, /* diamond     */
    {0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55}, /* netherrack  */
    {0x18, 0x3C, 0x66, 0x42, 0x42, 0x66, 0x3C, 0x18}, /* ender eye   */
    {0x18, 0x24, 0x42, 0x42, 0x42, 0x42, 0x24, 0x18}  /* portal ring */
};

static uint32_t ad_hash(uint32_t i) {
    return (i * 2654435761u + 61u) >> 24;
}

typedef struct {
    uint32_t idx;       /* toast slot 0..9 */
    int y;              /* card top edge, -40 means hidden above the screen */
    bool replay;        /* a recent keypress is replaying the latest toast */
    uint32_t frac;      /* 0..999 progress of the active phase */
    uint32_t phase_ms;  /* ms since the current entrance started */
    uint32_t land_ms;   /* entrance duration; lower rows stagger in after it */
} ad_toast_t;

static void ad_toast_of(const kso_state_t *s, ad_toast_t *t) {
    uint32_t now = s->now_ms;
    uint32_t p = now % AD_PERIOD;
    uint32_t cycle = now / AD_PERIOD;
    t->idx = cycle % AD_COUNT;
    t->frac = p * 1000u / AD_PERIOD;
    t->replay = false;
    t->y = -40;
    t->phase_ms = p;
    t->land_ms = AD_SLIDE;
    uint32_t r = now - s->last_press_ms; /* wrap-safe subtraction */
    if (r < AD_REPLAY_MS) {
        t->replay = true;
        t->idx = (s->last_press_ms / AD_PERIOD) % AD_COUNT;
        t->frac = r * 1000u / AD_REPLAY_MS;
        t->phase_ms = r;
        t->land_ms = 600u;
        uint32_t q = r < 600u ? r : 600u;
        t->y = -40 + kmo_ease_out_back(q, 600u) * 44 / 1000;
        return;
    }
    if (p < AD_HOLD_END) {
        if (p < AD_SLIDE) {
            /* Ease-out-back entrance: overshoots ~4 px past y=4, then settles. */
            t->y = -40 + kmo_ease_out_back(p, AD_SLIDE) * 44 / 1000;
        } else {
            t->y = 4;
        }
    } else if (p < AD_OUT_END) {
        uint32_t q = p - AD_HOLD_END;
        /* Ease-in exit: gentle start, fast launch back off the top. */
        t->y = 4 - kmo_ease_in(q, AD_OUT_END - AD_HOLD_END) * 44 / 1000;
    }
}

static void ad_header(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void ad_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

static void ad_card(kso_canvas_t *c, const ad_toast_t *t) {
    int y = t->y;
    if (y <= -34) return;
    kso_fill_round_rect(c, 1, y, 62, 32, 5, true);
    kso_fill_round_rect(c, 4, y + 3, 56, 26, 3, false);
    kso_blit_mask(c, 7, y + 6, 8, 8, AD_ICONS[t->idx], true);
    kso_draw_text(c, 19, y + 6, AD_TITLES[t->idx], true);
    /* Staggered reveal: divider at landing, ADVANCE! banner 100 ms later. */
    if (t->phase_ms >= t->land_ms) {
        kso_hline(c, 5, y + 17, 54, true);
        if (t->phase_ms >= t->land_ms + 100u) {
            kso_draw_text_centered(c, 32, y + 21, "ADVANCE!", true);
        }
    }
}

static void ad_big_icon(kso_canvas_t *c, int cx, int cy, uint32_t idx) {
    kso_rect(c, cx - 14, cy - 14, 28, 28, true);
    for (int j = 0; j < 8; j++) {
        for (int i = 0; i < 8; i++) {
            if (AD_ICONS[idx][j] & (uint8_t)(0x80u >> (unsigned)i)) {
                kso_fill_rect(c, cx - 12 + i * 3, cy - 12 + j * 3, 3, 3, true);
            }
        }
    }
}

static void ad_stars(kso_canvas_t *c, uint32_t now_ms) {
    for (uint32_t i = 0u; i < 40u; i++) {
        uint32_t h = ad_hash(i * 3u + 7u);
        int x = (int)(h % 64u);
        int y = 24 + (int)((h >> 8u) % 92u);
        /* Bayer-dithered twinkle: density ramps 16->0->16 per star on its
           own phase instead of a binary on/off blink (100 ms steps). */
        uint32_t tw = (now_ms / 100u + i * 5u + (h & 7u)) % 32u;
        int lvl = tw < 16u ? 16 - (int)tw : (int)tw - 16;
        kmo_dither_px(c, x, y, lvl);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    ad_toast_t t;
    ad_toast_of(s, &t);
    ad_header(c, s, "TOAST");
    ad_stars(c, s->now_ms);
    ad_card(c, &t);
    /* Big icon: 2 px anticipation dip in the 100 ms before each toast,
       released as it enters, then a bumped settle starting 100 ms after
       the card lands (follow-through behind the main body). */
    uint32_t p = s->now_ms % AD_PERIOD;
    int ioff = 0;
    if (p >= AD_PERIOD - 100u) {
        ioff = 2;
    } else if (p < 100u) {
        ioff = 2 - kmo_ease_out(p, 100u) * 2 / 1000;
    } else if (p >= AD_SLIDE && p < AD_SLIDE + 100u) {
        ioff = kmo_ease_in(p - AD_SLIDE, 100u) * 4 / 1000;
    } else if (p >= AD_SLIDE + 100u && p < AD_SLIDE + 400u) {
        ioff = (1000 - kmo_ease_out(p - AD_SLIDE - 100u, 300u)) * 4 / 1000;
    }
    ad_big_icon(c, 32, 62 + ioff, t.idx);
    kso_draw_text_centered(c, 32, 90, AD_TITLES[t.idx], true);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "L", true);
    ad_draw_u32(c, 10, 120, s->left_presses);
    kso_draw_text(c, 36, 120, "R", true);
    ad_draw_u32(c, 44, 120, s->right_presses);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    ad_toast_t t;
    ad_toast_of(s, &t);
    ad_header(c, s, "QUEUE");
    uint32_t cycle = s->now_ms / AD_PERIOD;
    for (uint32_t k = 0u; k < 4u; k++) {
        int y = 27 + (int)k * 15;
        uint32_t idx = (cycle + AD_COUNT - 1u - k) % AD_COUNT;
        bool cur = (idx == t.idx);
        if (cur) kso_fill_rect(c, 1, y - 2, 62, 13, true);
        kso_blit_mask(c, 5, y, 8, 8, AD_ICONS[idx], !cur);
        kso_draw_text(c, 17, y + 1, AD_TITLES[idx], !cur);
    }
    kso_draw_text(c, 2, 92, t.replay ? "REPLAY" : "NEXT", true);
    kso_rect(c, 2, 101, 60, 9, true);
    int w = (int)(t.frac * 58u / 1000u);
    if (w > 0) kso_fill_rect(c, 3, 102, w, 7, true);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "TOAST", true);
    ad_draw_u32(c, 36, 120, t.idx + 1u);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
