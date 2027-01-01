// Animation: balanced
/*
 * PoC 977 — "Brewing Stand"
 *
 * Balanced mode: ~10 fps while typing, throttled when idle. A three-bottle
 * brewing stand: bubbles rise inside each bottle, the blaze-powder FUEL gauge
 * is fed by the keypress counters, and a progress arrow tracks the 20 s brew
 * cycle. All motion derives from now_ms plus the press counters.
 *
 * Left:  three bottles on a stand over a flickering blaze flame, the FUEL
 *        gauge on top, and the brew progress arrow plus WPM in the footer.
 * Right: an ingredient slot whose icon follows the press count, a BREWING
 *        timer in seconds with a progress bar, and a dithered potion swirl
 *        rotating inside a round flask.
 *
 * Motion: the FUEL gauge eases to each new notch over 200 ms after a keypress
 * (snapping only on the 20->0 wrap so it never sweeps backwards), the
 * ingredient icon drops into its slot with an ease-out settle, and bottle
 * bubbles wobble on a sine instead of rising dead straight. Constant-rate
 * pours, the brew progress arrow/bar and the swirl stay linear on purpose
 * (they are progress indicators / ambient texture — restraint). The bottle
 * liquid and the flask swirl use Bayer ordered dithering (KMO_BAYER4 via
 * kmo_dither_px) for their fill density instead of a checkerboard / binary
 * threshold, so the potion reads as a soft dithered fade.
 */
#include "oled_canvas.h"
#include "kso_motion.h"

#define BR_CYCLE 20000u
#define BR_FUEL_MAX 20u

static uint32_t br_hash(uint32_t i) {
    return (i * 2654435761u + 131u) >> 24;
}

/* Original 8x8 ingredient icons, row-major MSB-first. */
static const uint8_t BR_INGR[5][8] = {
    {0x18, 0x3C, 0x7E, 0xFF, 0xFF, 0x7E, 0x3C, 0x18}, /* wart blob   */
    {0x18, 0x3C, 0x42, 0x42, 0x42, 0x42, 0x3C, 0x18}, /* spider eye  */
    {0x10, 0x38, 0x7C, 0x7C, 0x38, 0x38, 0x7C, 0x10}, /* blaze flame */
    {0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C}, /* sugar cube  */
    {0x18, 0x3C, 0x7E, 0xFF, 0x7E, 0x3C, 0x18, 0x00}  /* glowstone   */
};

static void br_header(kso_canvas_t *c, const kso_state_t *s, const char *label) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_fill_rect(c, 0, 0, 64, 20, false);
    kso_hline(c, 0, 20, 64, true);
    kso_draw_marquee_centered(c, 0, 64, 2, lname, s->now_ms, true);
    kso_draw_text_centered(c, 32, 11, label, true);
}

static void br_draw_u32(kso_canvas_t *c, int x, int y, uint32_t value) {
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

/* One bottle: glass outline, dithered liquid, rising bubble holes. */
static void br_bottle(kso_canvas_t *c, int cx, uint32_t now_ms, uint32_t seed) {
    kso_rect(c, cx - 6, 62, 12, 34, true);
    kso_rect(c, cx - 3, 54, 6, 8, true);
    kso_fill_rect(c, cx - 4, 51, 8, 3, true); /* cork */
    uint32_t lvl = (now_ms / 200u + seed * 333u) % 100u;
    int span = (int)(lvl * 30u / 100u); /* 0..30 px of liquid */
    int ltop = 94 - span;
    for (int y = ltop; y <= 94; y++) {
        for (int x = cx - 5; x <= cx + 4; x++) {
            /* Bayer 50% ordered dither for the liquid (was a checkerboard). */
            kmo_dither_px(c, x, y, 8);
        }
    }
    if (span > 0) {
        kso_hline(c, cx - 5, ltop, 10, true);
        for (uint32_t b = 0u; b < 3u; b++) {
            uint32_t by = (now_ms / (70u + b * 30u + seed * 13u) + b * 17u) % (uint32_t)span;
            int yy = 94 - (int)by;
            /* sine wobble so bubbles don't rise dead straight */
            int xx = cx - 3 + (int)(b * 3u) + kso_sin32(now_ms / 90u + b * 11u + seed * 5u) / 127;
            kso_px(c, xx, yy, false);
            kso_px(c, xx + 1, yy, false);
        }
    }
}

static void br_flame(kso_canvas_t *c, uint32_t now_ms) {
    int fh = 3 + (int)((now_ms / 130u) % 3u); /* 3..5 rows */
    for (int j = 0; j < fh; j++) {
        int y = 106 - j;
        int hw = (fh - j) / 2;
        kso_hline(c, 32 - hw, y, hw * 2 + 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    br_header(c, s, "BREW");
    /* fuel gauge fed by total keypresses; eases to each new notch */
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t fuel = total % (BR_FUEL_MAX + 1u);
    kso_draw_text(c, 2, 25, "FUEL", true);
    kso_rect(c, 28, 24, 34, 8, true);
    int fw = (int)(fuel * 32u / BR_FUEL_MAX);
    uint32_t since = s->now_ms - s->last_press_ms;
    if (total > 0u && since < 200u) {
        uint32_t prev = (total - 1u) % (BR_FUEL_MAX + 1u);
        if (prev < fuel) { /* skip the 20->0 wrap: snap instead of sweeping back */
            int fw_prev = (int)(prev * 32u / BR_FUEL_MAX);
            fw = fw_prev + (fw - fw_prev) * kmo_ease_out(since, 200u) / 1000;
        }
    }
    if (fw > 0) kso_fill_rect(c, 29, 25, fw, 6, true);
    for (int i = 0; i < 3; i++) {
        br_bottle(c, 14 + i * 18, s->now_ms, (uint32_t)i + 1u);
    }
    /* stand platform, legs and the blaze burner flame */
    kso_fill_rect(c, 6, 96, 52, 3, true);
    kso_vline(c, 8, 99, 6, true);
    kso_vline(c, 55, 99, 6, true);
    br_flame(c, s->now_ms);
    /* brew progress arrow */
    uint32_t prog = s->now_ms % BR_CYCLE;
    int len = (int)(prog * 44u / BR_CYCLE);
    kso_rect(c, 7, 111, 46, 7, true);
    if (len > 0) kso_fill_rect(c, 8, 112, len, 5, true);
    kso_line(c, 54, 112, 59, 114, true);
    kso_line(c, 54, 116, 59, 114, true);
    kso_hline(c, 0, 118, 64, true);
    kso_draw_text(c, 2, 120, "WPM", true);
    br_draw_u32(c, 26, 120, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    br_header(c, s, "POTION");
    kso_draw_text_centered(c, 32, 24, "INGREDIENT", true);
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t ingr = br_hash(total) % 5u;
    /* Ingredient drops into the slot with an ease-out settle after a press. */
    int ipop = 0;
    uint32_t since = s->now_ms - s->last_press_ms;
    if (total > 0u && since < 300u) {
        ipop = -(1000 - kmo_ease_out(since, 300u)) * 5 / 1000;
    }
    kso_rect(c, 22, 34, 20, 20, true);
    kso_blit_mask(c, 28, 40 + ipop, 8, 8, BR_INGR[ingr], true);
    kso_draw_text_centered(c, 32, 62, "BREWING", true);
    uint32_t prog = s->now_ms % BR_CYCLE;
    uint32_t secs = 20u - prog / 1000u;
    char buf[8];
    int n = 0;
    if (secs >= 10u) buf[n++] = (char)('0' + secs / 10u);
    buf[n++] = (char)('0' + secs % 10u);
    buf[n++] = 'S';
    buf[n] = '\0';
    kso_draw_text_centered(c, 32, 72, buf, true);
    kso_rect(c, 12, 84, 40, 6, true);
    int bw = (int)(prog * 38u / BR_CYCLE);
    if (bw > 0) kso_fill_rect(c, 13, 85, bw, 4, true);
    /* round flask with a rotating dithered swirl */
    int cx = 32, cy = 108, r = 17;
    kso_fill_circle(c, cx, cy, r + 1, true);
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy > r * r) continue;
            int v = dx * 2 + dy * 3 + (int)(s->now_ms / 60u);
            int pat = (v % 8 + 8) % 8;
            /* Bayer-dithered swirl: density follows the rotating pattern
               (levels 0..14) instead of a binary on/off threshold. */
            kmo_dither_px(c, cx + dx, cy + dy, pat * 2);
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
