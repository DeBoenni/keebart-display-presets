// Animation: events
/*
 * PoC 28 — "Layer Stack" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven layer overview: redraws only on a layer change, key press or
 * status change — nothing here reads now_ms, every pixel is a pure function
 * of the state snapshot.
 *
 * Left:  four stacked layer rows (L0..L3). The active row is a filled pill
 *        showing the current layer name with a ">" marker; below the stack
 *        the active layer index as a big digit.
 * Right: current layer name (marquee if longer than the pill), layer index,
 *        total switches seen (all presses on both halves) and hint lines.
 */
#include "oled_canvas.h"

/* Decimal into buf (>= 11 bytes); return digit count. */
static int u32_into(char *buf, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0u) { buf[0] = '0'; return 1; }
    while (v > 0u) {
        tmp[n++] = (char)('0' + v % 10u);
        v /= 10u;
    }
    for (int k = 0; k < n; k++) buf[k] = tmp[n - 1 - k];
    return n;
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int n = u32_into(buf, v);
    buf[n] = '\0';
    kso_draw_text(c, x, y, buf, true);
}

static void draw_big_char(kso_canvas_t *c, int x, int y, char ch, int scale, bool on) {
    unsigned char u = (unsigned char)ch;
    if (u < 32u || u > 126u) u = (unsigned char)'?';
    const uint8_t *g = KSO_FONT_5X7[u - 32u];
    for (int col = 0; col < 5; col++) {
        for (int row = 0; row < 7; row++) {
            if (g[col] & (uint8_t)(1u << row)) {
                kso_fill_rect(c, x + col * scale, y + row * scale, scale, scale, on);
            }
        }
    }
}

static void draw_big(kso_canvas_t *c, int x, int y, const char *t, int scale, bool on) {
    for (; *t; t++, x += 6 * scale) draw_big_char(c, x, y, *t, scale, on);
}

/* One layer row: filled pill + ">" when active, outline otherwise. */
static void layer_row(kso_canvas_t *c, int y, bool active, const char *label) {
    if (active) {
        kso_fill_round_rect(c, 2, y, 60, 15, 4, true);
        kso_draw_text(c, 6, y + 4, label, false);
        kso_draw_text(c, 54, y + 4, ">", false);
    } else {
        kso_round_rect(c, 2, y, 60, 15, 4, true);
        kso_draw_text(c, 6, y + 4, label, true);
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "STACK", true);

    int active = s->layer > 3u ? 3 : (int)s->layer;
    for (int i = 0; i < 4; i++) {
        int y = 14 + i * 20;                    /* 14, 34, 54, 74 */
        char lab[9];
        if (i == active) {
            const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
            int k = 0;
            while (nm[k] && k < 8) { lab[k] = nm[k]; k++; }
            lab[k] = '\0';
        } else {
            lab[0] = 'L';
            lab[1] = (char)('0' + i);
            lab[2] = '\0';
        }
        layer_row(c, y, i == active, lab);
    }

    kso_hline(c, 2, 94, 60, true);
    kso_draw_text(c, 2, 100, "ACTIVE", true);
    char d[2] = { (char)('0' + active), '\0' };
    draw_big(c, 44, 98, d, 3, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "INFO", true);

    /* Layer name, scrolling only if wider than the screen. */
    const char *nm = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 0, (int)KSO_WIDTH, 12, nm, 0u, true);

    kso_hline(c, 2, 26, 60, true);

    kso_draw_text(c, 2, 34, "LYR", true);
    draw_u32(c, 20, 34, s->layer);

    /* Switches seen = every key press on both halves, saturated for int32. */
    uint32_t total = s->left_presses + s->right_presses;
    kso_draw_text(c, 2, 48, "SWITCHES", true);
    draw_u32(c, 2, 58, total > 99999u ? 99999u : total);

    kso_hline(c, 2, 70, 60, true);

    /* Hint lines. */
    kso_draw_text(c, 2, 78, s->layer >= 3u ? "TOP LAYER" : "MORE ABOVE", true);
    kso_draw_text(c, 2, 90, "MO HOLDS", true);
    kso_draw_text(c, 2, 102, "TG TOGGLES", true);

    kso_hline(c, 2, 112, 60, true);
    kso_draw_text(c, 2, 118, "KEY", true);
    if (s->last_key[0]) kso_draw_text(c, 26, 118, s->last_key, true);
    else kso_draw_text(c, 26, 118, "-", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
