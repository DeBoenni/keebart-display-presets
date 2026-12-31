// Animation: events
/*
 * PoC 214 — "ASCII Sprite Gallery" (OLED 64x128, Sofle Choc Pro).
 *
 * Event-driven: a pure function of layer and last_key — no now_ms at all,
 * so the frame only changes when the layer or the last key changes.
 *
 * Left:  one of four classic ASCII-art sprites (cat / skull / invader /
 *        butterfly) in the 5x7 font, chosen by layer, with layer pips and
 *        a "L<n> <name>" tag.
 * Right: a different sprite variant (layer + 2) below a speech bubble that
 *        carries the last key.
 */
#include "oled_canvas.h"

static const char *const SPRITES[4][3] = {
    { " /\\_/\\", "( o.o )", " > ^ < " },       /* 0 cat */
    { " .---. ", "(o) (o)", " |vvv| " },        /* 1 skull */
    { " >(..)<", " /|||\\ ", "  | |  " },       /* 2 invader */
    { "(\\/)(\\/)", "  (oo)  ", "   )(   " }   /* 3 butterfly */
};

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int idx = (int)(s->layer % 4u);

    kso_draw_text_centered(c, 32, 4, "GALLERY", true);
    kso_hline(c, 4, 14, 56, true);

    /* chosen sprite, one line per row, centered */
    for (int i = 0; i < 3; i++) {
        kso_draw_text_centered(c, 32, 28 + i * 12, SPRITES[idx][i], true);
    }

    /* layer pips: active one filled */
    for (int i = 0; i < 4; i++) {
        if (i == idx) kso_fill_round_rect(c, 22 + i * 6, 72, 5, 5, 2, true);
        else kso_rect(c, 22 + i * 6, 72, 5, 5, true);
    }

    /* layer tag "L<n> <name>", truncated to 10 chars */
    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    char row[11];
    char tmp[4];
    int ti = 0;
    int i = 0;
    row[i++] = 'L';
    uint8_t l = s->layer;
    do {
        tmp[ti++] = (char)('0' + (l % 10u));
        l /= 10u;
    } while (l > 0u && ti < 3);
    while (ti > 0 && i < 8) row[i++] = tmp[--ti];
    if (i < 9) row[i++] = ' ';
    for (int k = 0; lname[k] && i < 10; k++) row[i++] = lname[k];
    row[i] = '\0';
    kso_draw_text_centered(c, 32, 92, row, true);

    kso_draw_text_centered(c, 32, 112, "ASCII ART", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx = (int)((s->layer + 2u) % 4u);

    /* speech bubble with the last key */
    kso_round_rect(c, 6, 6, 52, 24, 7, true);
    kso_line(c, 18, 30, 14, 38, true);              /* tail */
    kso_line(c, 24, 30, 15, 38, true);
    kso_px(c, 14, 37, true);
    kso_px(c, 15, 37, true);
    const char *key = s->last_key[0] ? s->last_key : "...";
    kso_draw_marquee_centered(c, 9, 46, 14, key, 0u, true);

    /* the other sprite variant */
    for (int i = 0; i < 3; i++) {
        kso_draw_text_centered(c, 32, 52 + i * 12, SPRITES[idx][i], true);
    }

    char tag[3];
    tag[0] = 'V';
    tag[1] = (char)('0' + idx + 1);
    tag[2] = '\0';
    kso_draw_text_centered(c, 32, 94, tag, true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 112, lname, 0u, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
