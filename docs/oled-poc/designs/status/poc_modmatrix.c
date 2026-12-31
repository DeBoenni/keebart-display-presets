// Animation: events
/*
 * PoC 29 — "Modifier Matrix" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven modifier/lock inspector: a modifier edge, a lock change or a
 * new WPM value repaints the frame, so the panel is idle between presses.
 * Nothing here reads now_ms — every pixel is a pure function of the state.
 *
 * Left:  2x2 matrix of CTRL / SHFT / ALT / GUI cells, a cell filled while
 *        its bit is held (live or oneshot), a chip with the combined
 *        "CTRL+SHFT" style token, and a row of four bit squares.
 * Right: lock list (NUM, CAPS, SCR, CW) as checkbox rows, an oneshot hint
 *        with armed/idle state, and the held-modifier count.
 */
#include "oled_canvas.h"

static const uint8_t MOD_BIT[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_NAME[4][5] = { "CTRL", "SHFT", "ALT", "GUI" };
static const char MOD_LET[4][2] = { "C", "S", "A", "G" };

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

static int mod_count(uint8_t mods) {
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (mods & MOD_BIT[i]) n++;
    }
    return n;
}

/* Combined held-modifier token, truncated to 9 chars (buf >= 12 bytes). */
static void combo_text(uint8_t mods, char *buf) {
    int i = 0;
    for (int k = 0; k < 4; k++) {
        if (mods & MOD_BIT[k]) {
            if (i > 0 && i < 9) buf[i++] = '+';
            for (int j = 0; MOD_NAME[k][j] && i < 9; j++) buf[i++] = MOD_NAME[k][j];
        }
    }
    if (i == 0) {
        buf[i++] = 'N'; buf[i++] = 'O'; buf[i++] = 'N'; buf[i++] = 'E';
    }
    buf[i] = '\0';
}

/* One matrix cell: filled + black label while held, outline otherwise. */
static void mod_cell(kso_canvas_t *c, int x, int y, bool held, const char *label) {
    if (held) {
        kso_fill_round_rect(c, x, y, 27, 24, 4, true);
        kso_draw_text_centered(c, x + 13, y + 9, label, false);
    } else {
        kso_round_rect(c, x, y, 27, 24, 4, true);
        kso_draw_text_centered(c, x + 13, y + 9, label, true);
    }
}

/* Lock checkbox row: square box filled when on, label at the left. */
static void lock_row(kso_canvas_t *c, int y, bool on, const char *label) {
    kso_rect(c, 2, y, 60, 10, true);
    if (on) kso_fill_rect(c, 5, y + 1, 8, 8, true);
    else kso_rect(c, 5, y + 1, 8, 8, true);
    kso_draw_text(c, 18, y + 2, label, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "MODS", true);

    mod_cell(c, 2, 14, (s->mods & KSO_MOD_CTRL) != 0, "CTRL");
    mod_cell(c, 35, 14, (s->mods & KSO_MOD_SHIFT) != 0, "SHFT");
    mod_cell(c, 2, 44, (s->mods & KSO_MOD_ALT) != 0, "ALT");
    mod_cell(c, 35, 44, (s->mods & KSO_MOD_GUI) != 0, "GUI");

    /* live combination token */
    kso_rect(c, 2, 78, 60, 16, true);
    char cb[12];
    combo_text(s->mods, cb);
    kso_draw_text_centered(c, 32, 83, cb, true);

    /* raw bits as labelled squares */
    for (int i = 0; i < 4; i++) {
        int x = 4 + i * 16;
        if (s->mods & MOD_BIT[i]) kso_fill_rect(c, x, 102, 8, 8, true);
        else kso_rect(c, x, 102, 8, 8, true);
        kso_draw_text_centered(c, x + 4, 112, MOD_LET[i], true);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    kso_draw_text_centered(c, 32, 2, "LOCKS", true);
    lock_row(c, 12, (s->locks & KSO_LOCK_NUM) != 0, "NUM");
    lock_row(c, 26, (s->locks & KSO_LOCK_CAPS) != 0, "CAPS");
    lock_row(c, 40, (s->locks & KSO_LOCK_SCROLL) != 0, "SCR");
    lock_row(c, 54, (s->locks & KSO_LOCK_CAPS_WORD) != 0, "CW");

    kso_hline(c, 2, 70, 60, true);

    /* oneshot hint: oneshot modifiers apply to the next key only */
    kso_draw_text(c, 2, 78, "ONESHOT", true);
    kso_draw_text(c, 2, 90, "1 KEY ONLY", true);
    kso_draw_text_centered(c, 32, 102, s->mods != 0u ? "OS ARMED" : "OS IDLE", true);

    kso_hline(c, 2, 112, 60, true);
    kso_draw_text(c, 2, 118, "HELD", true);
    char d[4];
    int n = u32_into(d, (uint32_t)mod_count(s->mods));
    d[n] = '\0';
    kso_draw_text(c, 32, 118, d, true);
    kso_draw_text(c, 40, 118, "/4", true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
