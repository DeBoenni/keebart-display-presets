// Animation: events
/*
 * PoC 95 — "Comic POW!" (OLED 64x128, Sofle Choc Pro).
 *
 * Events mode: there is no persistent animation state. Each snapshot picks a
 * word from the press total and an age bucket from last_press_ms/now_ms: a
 * recent press holds a starburst for 500 ms, then becomes scattered dots.
 * The host can therefore redraw on key/status events without a timer or a
 * polling loop; a newer snapshot simply selects the next age bucket.
 *
 * Left:  an original geometric comic panel with a halftone field, two-line
 *        border, radiating speed lines, and a spiky balloon. POW!, BAM!, ZAP!
 *        and WHAM! cycle deterministically; the action word uses 2x2 font
 *        pixels. Idle panels invite typing, while old bursts leave dots.
 * Right: a 2x2 grid of mini panels. The current word is inverted in sequence,
 *        with a fresh-press outline flash, and ISSUE # shows the total presses.
 */
#include "oled_canvas.h"

#define POW_HOLD_MS 500u
#define POW_SCATTER_MS 950u
#define POW_CX 32
#define POW_CY 60

/* Generic action words and an original five-pixel spark, not character art. */
static const char POW_WORDS[4][6] = { "POW!", "BAM!", "ZAP!", "WHAM!" };
static const char PANEL_WORDS[4][5] = { "POW", "BAM", "ZAP", "WHAM" };
static const uint8_t SPARK_MASK[5] = {
    0x04u,                         /* ..#.. */
    0x0Eu,                         /* .###. */
    0x1Fu,                         /* ##### */
    0x0Eu,                         /* .###. */
    0x04u                          /* ..#.. */
};

/* Unsigned hash overflow is intentional: it gives repeatable placement. */
static uint32_t pow_hash(uint32_t n) {
    n = n * 2654435761u + 97u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    return n;
}

/* Saturate only at the abstract counter limit; normal totals are exact. */
static uint32_t press_total(const kso_state_t *s) {
    if (s->left_presses > UINT32_MAX - s->right_presses) return UINT32_MAX;
    return s->left_presses + s->right_presses;
}

/* First press is POW!, then BAM!, ZAP!, WHAM!, and back to POW!. */
static unsigned word_slot(uint32_t total) {
    return total == 0u ? 0u : (unsigned)((total - 1u) % 4u);
}

/* Unsigned subtraction handles rollover; high-bit deltas are future/old. */
static bool get_press_age(const kso_state_t *s, uint32_t total, uint32_t *age) {
    uint32_t delta;
    if (total == 0u && s->last_press_ms == 0u && s->last_key[0] == '\0') return false;
    delta = s->now_ms - s->last_press_ms;
    if (delta > 0x7FFFFFFFu) return false;
    *age = delta;
    return true;
}

/* Decimal into an 11-byte buffer; returns the first digit. */
static const char *fmt_u32(char *buf, uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v != 0u);
    return buf + i;
}

/* Integer-scaled 5x7 text: every font pixel becomes a scale x scale block. */
static void draw_scaled(kso_canvas_t *c, int x, int y, const char *text, int scale) {
    for (int n = 0; text[n] != '\0'; n++) {
        unsigned char u = (unsigned char)text[n];
        if (u < 32u || u > 126u) u = '?';
        for (int col = 0; col < 5; col++) {
            uint8_t bits = KSO_FONT_5X7[u - 32u][col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x + n * 6 * scale + col * scale,
                                  y + row * scale, scale, scale, true);
                }
            }
        }
    }
}

static void draw_scaled_centered(kso_canvas_t *c, int cx, int y,
                                 const char *text, int scale) {
    int w = kso_text_width(text) * scale;
    draw_scaled(c, cx - w / 2, y, text, scale);
}

static void draw_u32_right(kso_canvas_t *c, int right, int y, uint32_t v) {
    char buf[11];
    const char *num = fmt_u32(buf, v);
    kso_draw_text(c, right - kso_text_width(num), y, num, true);
}

/* Keep ordinary issue numbers bold, but clip extreme counters safely. */
static void draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v, int scale) {
    char buf[11];
    const char *num = fmt_u32(buf, v);
    int w = kso_text_width(num);
    if (w * scale <= 56) {
        draw_scaled_centered(c, cx, y, num, scale);
    } else if (w <= 56) {
        kso_draw_text_centered(c, cx, y, num, true);
    } else {
        kso_draw_marquee_centered(c, 4, 56, y, num, 0u, true);
    }
}

/* A heavy two-line panel frame, redrawn last to contain the burst. */
static void panel_border(kso_canvas_t *c) {
    kso_rect(c, 0, 0, 64, 128, true);
    kso_rect(c, 2, 2, 60, 124, true);
    kso_fill_rect(c, 0, 0, 10, 2, true);
    kso_fill_rect(c, 54, 0, 10, 2, true);
    kso_fill_rect(c, 0, 126, 10, 2, true);
    kso_fill_rect(c, 54, 126, 10, 2, true);
}

/* Sparse, deterministic halftone dots; density rises with typing energy. */
static void halftone(kso_canvas_t *c, uint32_t seed, unsigned density) {
    for (int y = 18; y < 103; y += 4) {
        for (int x = 5; x < 60; x += 4) {
            uint32_t h = pow_hash((uint32_t)x + (uint32_t)y * 64u + seed) >> 24;
            if ((h & 7u) < density) {
                kso_px(c, x, y, true);
                if ((h & 8u) != 0u) kso_px(c, x + 1, y, true);
            }
        }
    }
}

/* Short rays stay outside the balloon and make the press feel explosive. */
static void speed_lines(kso_canvas_t *c, uint32_t seed) {
    for (int i = 0; i < 12; i++) {
        uint32_t h = pow_hash(seed + (uint32_t)i * 17u);
        uint32_t phase = (uint32_t)i * 3u + (h & 3u);
        int dx = kso_sin32(phase);
        int dy = kso_sin32(phase + 8u);
        int r0 = 32 + (int)(h & 3u);
        int r1 = 40 + (int)((h >> 3) & 7u);
        int x0 = POW_CX + dx * r0 / 127;
        int y0 = POW_CY + dy * (r0 * 3 / 4) / 127;
        int x1 = POW_CX + dx * r1 / 127;
        int y1 = POW_CY + dy * (r1 * 3 / 4) / 127;
        kso_line(c, x0, y0, x1, y1, true);
    }
}

/* Alternating radii make an original 16-point starburst outline. */
static void starburst(kso_canvas_t *c, const char *word, uint32_t seed) {
    int xs[16];
    int ys[16];
    for (int i = 0; i < 16; i++) {
        uint32_t phase = (uint32_t)i * 2u + (seed & 1u);
        int rx = (i & 1) == 0 ? 30 : 21;
        int ry = (i & 1) == 0 ? 30 : 20;
        xs[i] = POW_CX + kso_sin32(phase) * rx / 127;
        ys[i] = POW_CY + kso_sin32(phase + 8u) * ry / 127;
    }
    for (int i = 0; i < 16; i++) {
        int j = (i + 1) & 15;
        kso_line(c, xs[i], ys[i], xs[j], ys[j], true);
        if ((i & 1) == 0) kso_line(c, POW_CX, POW_CY, xs[i], ys[i], true);
    }

    /* Clear a rounded caption area so the 2x word remains crisp. */
    int bw = kso_text_width(word) * 2 + 6;
    if (bw > 60) bw = 60;
    int bx = POW_CX - bw / 2;
    int by = POW_CY - 11;
    kso_fill_round_rect(c, bx, by, bw, 23, 8, false);
    kso_round_rect(c, bx, by, bw, 23, 8, true);
    draw_scaled_centered(c, POW_CX, POW_CY - 7, word, 2);
}

/* After the hold, the same deterministic rays become separated ink dots. */
static void scatter_dots(kso_canvas_t *c, uint32_t age, uint32_t seed) {
    uint32_t t = age - POW_HOLD_MS;
    for (int i = 0; i < 28; i++) {
        uint32_t h = pow_hash(seed + (uint32_t)i * 2654435761u);
        uint32_t phase = ((uint32_t)i * 2u + (h & 7u)) & 31u;
        int dx = kso_sin32(phase);
        int dy = kso_sin32(phase + 8u);
        uint32_t speed = 14u + (h & 15u);
        int dist = 8 + (int)((t + 1u) * speed / 450u);
        int x = POW_CX + dx * dist / 127;
        int y = POW_CY + dy * (dist * 3 / 4) / 127;
        if ((h & 3u) != 0u) kso_fill_rect(c, x, y, 2, 2, true);
        else kso_px(c, x, y, true);
    }
}

static void idle_left(kso_canvas_t *c) {
    kso_round_rect(c, 12, 43, 40, 34, 9, true);
    kso_blit_mask(c, 30, 36, 5, 5, SPARK_MASK, true);
    kso_draw_text_centered(c, 32, 51, "READY", true);
    kso_draw_text_centered(c, 32, 63, "TYPE!", true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t age = 0u;
    bool has_age = get_press_age(s, total, &age);
    bool fresh = has_age && age < POW_HOLD_MS;
    bool scattering = has_age && age >= POW_HOLD_MS && age < POW_SCATTER_MS;
    unsigned slot = word_slot(total);
    uint32_t seed = total * 2654435761u + s->last_press_ms;
    unsigned density = 2u + (s->wpm >= 35u ? 1u : 0u) + (fresh ? 1u : 0u);

    halftone(c, seed, density);
    kso_draw_text_centered(c, 32, 6, "COMIC", true);
    kso_hline(c, 6, 15, 52, true);

    if (fresh) {
        speed_lines(c, seed);
        starburst(c, POW_WORDS[slot], seed);
    } else if (scattering) {
        scatter_dots(c, age, seed);
        kso_fill_rect(c, 14, 84, 36, 10, false);
        kso_draw_text_centered(c, 32, 86, "AGAIN!", true);
    } else {
        idle_left(c);
    }

    kso_hline(c, 5, 102, 54, true);
    kso_draw_text(c, 5, 107, "WPM", true);
    draw_u32_right(c, 59, 107, s->wpm);
    kso_draw_text(c, 5, 116, "L", true);
    draw_u32_right(c, 29, 116, s->left_presses);
    kso_draw_text(c, 34, 116, "R", true);
    draw_u32_right(c, 59, 116, s->right_presses);
    panel_border(c);
}

/* One mini panel: inverse video is the currently selected action word. */
static void mini_panel(kso_canvas_t *c, int x, int y, unsigned index,
                       bool active, bool fresh) {
    const int w = 27;
    const int h = 28;
    char label[2] = { (char)('1' + (int)index), '\0' };
    bool ink = !active;

    kso_fill_rect(c, x + 1, y + 1, w - 2, h - 2, active);
    kso_rect(c, x, y, w, h, true);
    kso_draw_text(c, x + 3, y + 3, label, ink);
    kso_draw_text_centered(c, x + w / 2, y + 12, PANEL_WORDS[index], ink);
    kso_blit_mask(c, x + w / 2 - 2, y + h - 7, 5, 5, SPARK_MASK, ink);

    if (active && fresh) {
        kso_hline(c, x + 5, y - 2, w - 10, true);
        kso_hline(c, x + 5, y + h + 1, w - 10, true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = press_total(s);
    uint32_t age = 0u;
    bool has_age = get_press_age(s, total, &age);
    bool fresh = has_age && age < POW_HOLD_MS;
    unsigned active = word_slot(total);
    uint32_t seed = total * 2654435761u + s->last_press_ms;

    halftone(c, seed, fresh ? 3u : 2u);
    kso_draw_text_centered(c, 32, 6, "ACTION", true);
    kso_hline(c, 6, 15, 52, true);

    for (unsigned i = 0; i < 4u; i++) {
        int x = 4 + (int)(i & 1u) * 29;
        int y = 19 + (int)(i / 2u) * 31;
        mini_panel(c, x, y, i, i == active, fresh);
    }

    kso_draw_text_centered(c, 32, 84, "ISSUE #", true);
    draw_u32_centered(c, 32, 94, total, 2);
    kso_hline(c, 5, 109, 54, true);
    kso_draw_text(c, 5, 115, "WPM", true);
    draw_u32_right(c, 59, 115, s->wpm);
    panel_border(c);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
