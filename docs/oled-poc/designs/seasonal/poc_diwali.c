// Animation: balanced
/*
 * PoC 930 - "Diwali Diya Lanterns" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s. Every frame is stateless and deterministic from now_ms plus the state
 * snapshot. Recent typing runs a pulse through the lamps; cumulative presses
 * enable more diyas.
 *
 * Left:  dotted hanging chains, a swaying geometric lantern with a filled
 *        body and cleared diamond cutouts, traveling filled/outline diamonds,
 *        and a fanned tassel. The layer name and WPM frame the scene.
 * Right: rotating, twinkling concentric-dot rangoli above five diya bowls.
 *        Teardrop flames flicker with sin32 and a hash; a traveling outline
 *        and the typing pulse move through the row as presses light more lamps.
 */
#include "oled_canvas.h"

#define DW_LAMP_COUNT 5
#define DW_PULSE_MS 1600u

/* Deterministic pseudo-random bits for flicker and rangoli twinkle. */
static uint32_t dw_hash(uint32_t n) {
    n ^= n >> 16;
    n *= 2654435761u;
    n += 97u;
    n ^= n >> 13;
    return n;
}

/* Typing energy 0..4: a stronger lantern sway and taller flames. */
static int dw_energy(const kso_state_t *s) {
    uint32_t age = s->now_ms - s->last_press_ms;
    int energy = (int)(s->wpm / 22u);
    if (age < DW_PULSE_MS) energy += 2;
    if (energy > 4) energy = 4;
    return energy;
}

/* Filled diamond, used both to carve the lantern and to light its islands. */
static void dw_diamond_fill(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    for (int dy = -r; dy <= r; dy++) {
        int ad = dy < 0 ? -dy : dy;
        int half = r - ad;
        kso_hline(c, cx - half, cy + dy, 2 * half + 1, on);
    }
}

static void dw_diamond_outline(kso_canvas_t *c, int cx, int cy, int r, bool on) {
    kso_line(c, cx, cy - r, cx + r, cy, on);
    kso_line(c, cx + r, cy, cx, cy + r, on);
    kso_line(c, cx, cy + r, cx - r, cy, on);
    kso_line(c, cx - r, cy, cx, cy - r, on);
}

/* A pointed teardrop: rounded base, broad lower shoulder, narrow tip. */
static void dw_flame(kso_canvas_t *c, int cx, int base_y, int h, bool filled) {
    if (h < 3) h = 3;
    int shoulder = h / 3 + 1;
    for (int row = 0; row < h; row++) {
        int half;
        if (row == 0) half = 1;
        else if (row < shoulder) half = 2;
        else if (row == h - 1) half = 0;
        else half = ((h - 1 - row) * 2) / (h - shoulder);

        int y = base_y - row;
        if (filled) {
            kso_hline(c, cx - half, y, 2 * half + 1, true);
        } else {
            kso_px(c, cx - half, y, true);
            kso_px(c, cx + half, y, true);
            if (row == 0 || row == h - 1) {
                kso_hline(c, cx - half, y, 2 * half + 1, true);
            }
        }
    }
}

/* Small diya bowl; unlit bowls retain their rim and curved outline. */
static void dw_bowl(kso_canvas_t *c, int cx, int y, bool filled) {
    kso_hline(c, cx - 5, y, 11, true);
    for (int row = 1; row <= 5; row++) {
        int half = 5 - (row * 4) / 5;
        if (filled) {
            kso_hline(c, cx - half, y + row, 2 * half + 1, true);
        } else {
            kso_px(c, cx - half, y + row, true);
            kso_px(c, cx + half, y + row, true);
        }
    }
    kso_hline(c, cx - 1, y + 6, 3, true);
    kso_px(c, cx, y - 1, true);             /* wick */
}

static int dw_format_u32(char buf[11], uint32_t v) {
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        buf[--i] = '0';
        return i;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    return i;
}

static void dw_draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = dw_format_u32(buf, v);
    kso_draw_text(c, x, y, buf + i, true);
}

static void dw_draw_u32_centered(kso_canvas_t *c, int cx, int y, uint32_t v) {
    char buf[11];
    int i = dw_format_u32(buf, v);
    kso_draw_text_centered(c, cx, y, buf + i, true);
}

/* Chains, lantern body, carved diamonds, caps, and tassel. */
static void dw_lantern(kso_canvas_t *c, const kso_state_t *s) {
    static const int8_t DX[4] = {0, -13, 13, 0};
    static const int8_t DY[4] = {46, 60, 60, 76};

    int sway = (kso_sin32(s->now_ms / 650u) * (2 + dw_energy(s))) / 127;
    int cx = 32 + sway;
    uint32_t age = s->now_ms - s->last_press_ms;
    bool pulse = age < DW_PULSE_MS;
    uint32_t pulse_pos = (age / 180u) % 4u;
    uint32_t travel = (s->now_ms / 220u + (uint32_t)s->layer) % 4u;

    /* Fixed-length dotted chains and a small top bar. */
    kso_hline(c, cx - 17, 9, 35, true);
    for (int y = 11; y <= 26; y += 3) {
        kso_px(c, cx - 12, y, true);
        kso_px(c, cx - 12, y + 1, true);
        kso_px(c, cx + 12, y, true);
        kso_px(c, cx + 12, y + 1, true);
    }
    kso_fill_circle(c, cx, 27, 2, true);
    kso_fill_round_rect(c, cx - 9, 29, 19, 4, 2, true);

    /* Filled geometric silhouette: ramped shoulders and a tapered base. */
    for (int y = 33; y <= 89; y++) {
        int half;
        if (y <= 42) half = 10 + ((y - 33) * 14) / 9;
        else if (y <= 71) half = 24;
        else half = 24 - ((y - 71) * 16) / 18;
        kso_hline(c, cx - half, y, 2 * half + 1, true);
    }

    /* Carve four diamonds, then alternate filled islands and outline cuts. */
    for (int i = 0; i < 4; i++) {
        int x = cx + DX[i];
        int y = DY[i];
        bool pulse_here = pulse && (uint32_t)i == pulse_pos;
        bool filled = ((travel + (uint32_t)i) & 3u) == 0u || pulse_here;
        dw_diamond_fill(c, x, y, 6, false);
        if (filled) dw_diamond_fill(c, x, y, pulse_here ? 4 : 3, true);
        else dw_diamond_outline(c, x, y, 4, true);
    }

    kso_fill_round_rect(c, cx - 10, 90, 21, 4, 2, true);
    kso_vline(c, cx, 94, 6, true);
    kso_fill_circle(c, cx, 100, 2, true);
    for (int i = 0; i < 5; i++) {
        kso_line(c, cx, 102, cx - 8 + i * 4, 112, true);
        kso_px(c, cx - 8 + i * 4, 113, true);
    }
}

/* Concentric rings of dots; each ring has its own count and phase offset. */
static void dw_rangoli(kso_canvas_t *c, const kso_state_t *s) {
    const int cy = 39;
    kso_fill_circle(c, 32, cy, 2, true);
    for (int ring = 0; ring < 4; ring++) {
        int radius = 7 + ring * 6;
        int count = 8 + ring * 4;
        for (int j = 0; j < count; j++) {
            uint32_t phase = s->now_ms / 500u + (uint32_t)ring * 5u +
                             (uint32_t)s->layer * 3u +
                             (uint32_t)j * 32u / (uint32_t)count;
            int x = 32 + (kso_sin32(phase + 8u) * radius) / 127;
            int y = cy + (kso_sin32(phase) * radius) / 127;
            uint32_t h = dw_hash(s->now_ms / 170u + (uint32_t)ring * 31u +
                                 (uint32_t)j * 17u);
            if (ring != 0 && (h & 7u) == 0u) continue;
            kso_px(c, x, y, true);
            if ((h & 3u) == 0u) {
                kso_px(c, x + 1, y, true);
                kso_px(c, x, y + 1, true);
                kso_px(c, x + 1, y + 1, true);
            }
        }
    }
}

/* Five lamps: press count enables them, travel and typing modulate fill. */
static void dw_diyas(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t total = s->left_presses + s->right_presses;
    uint32_t lit = 1u + total / 20u;
    if (lit > (uint32_t)DW_LAMP_COUNT) lit = (uint32_t)DW_LAMP_COUNT;

    uint32_t age = s->now_ms - s->last_press_ms;
    bool pulse = age < DW_PULSE_MS;
    uint32_t pulse_pos = (age / 180u) % (uint32_t)DW_LAMP_COUNT;
    uint32_t travel = (s->now_ms / 220u + (uint32_t)s->layer) %
                      (uint32_t)DW_LAMP_COUNT;
    int energy = dw_energy(s);

    for (int i = 0; i < DW_LAMP_COUNT; i++) {
        int cx = 7 + i * 12;
        bool enabled = (uint32_t)i < lit;
        bool pulse_here = pulse && (uint32_t)i == pulse_pos;
        bool traveling_outline = enabled &&
                                 (travel + (uint32_t)i) % (uint32_t)DW_LAMP_COUNT == 0u;
        bool filled = (enabled && !traveling_outline) || pulse_here;

        uint32_t h = dw_hash((s->now_ms / 110u) ^
                             ((uint32_t)i * 2654435761u + 97u));
        int flicker = (kso_sin32(s->now_ms / 95u + (uint32_t)i * 5u) + 127) / 64;
        int height = 4 + flicker + (int)((h >> 24) & 3u) + energy + (filled ? 2 : 0);
        dw_flame(c, cx, 90, height, filled);
        dw_bowl(c, cx, 92, filled);
    }

    kso_hline(c, 2, 101, 60, true);
    if (pulse) {
        int x = 7 + (int)pulse_pos * 12;
        kso_px(c, x, 100, true);
        kso_fill_circle(c, x, 102, 1, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 1, lname, s->now_ms, true);
    dw_lantern(c, s);
    kso_draw_text(c, 2, 118, "WPM", true);
    dw_draw_u32(c, 26, 118, s->wpm);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 1, "DIWALI", true);
    dw_rangoli(c, s);
    dw_diyas(c, s);
    kso_draw_text_centered(c, 32, 107, "PRESSES", true);
    dw_draw_u32_centered(c, 32, 118, s->left_presses + s->right_presses);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
