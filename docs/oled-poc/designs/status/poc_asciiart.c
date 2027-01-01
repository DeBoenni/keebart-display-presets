// Animation: balanced
/*
 * PoC 214 — "ASCII Sprite Gallery" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: the gallery performs a one-shot eased entrance whenever the
 * layer or the press count changes, then holds perfectly still (restraint:
 * no ambient loops competing with the reading eye).
 *
 * Left:  one of four classic ASCII-art sprites (cat / skull / invader /
 *        butterfly) in the 5x7 font, chosen by layer, with layer pips and
 *        a "L<n> <name>" tag.
 * Right: a different sprite variant (layer + 2) below a speech bubble that
 *        carries the last key.
 *
 * Motion: ease-out family for every entrance (decelerate into rest); no
 *         linear motion anywhere — this design has no continuous loops.
 *         Hero:    the chosen sprite — its three rows cascade in with a
 *                  100 ms stagger (300 ms total), each row sliding up 4 px
 *                  on an ease-out curve with a Bayer-dithered fade-in.
 *         Support: speech bubble / header rule / layer pips — smaller,
 *                  faster ease-out moves that never compete with the sprite.
 *         Texture: none. Restraint: the gallery holds still between events
 *                  so the eye has a home on the 64x128 canvas.
 *         Anticipation: the header rule retracts 2 px for 100 ms and the
 *                  active pip dips 1 px before the sprite cascade begins.
 *         Follow-through: the "L<n> <name>" tag lands 100 ms after the last
 *                  sprite row settles.
 *         All durations are multiples of 100 ms (100/200/300/400/700 ms).
 */
#include "oled_canvas.h"

#define GAL_STAGGER_MS   100u
#define GAL_ROW_MS       400u
#define GAL_SETTLE_MS    200u
#define GAL_TAG_DELAY_MS 100u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  /* first quarter of the sine table */
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* 5x7 text drawn through a Bayer fade level (0..16). */
static void draw_text_fade(kso_canvas_t *c, int x, int y, const char *text, int level) {
    for (; *text; text++, x += 6) {
        unsigned char u = (unsigned char)*text;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int row = 0; row < 7; row++) {
                if ((bits & (uint8_t)(1u << row)) != 0u) {
                    int px = x + col;
                    int py = y + row;
                    if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                }
            }
        }
    }
}

static void draw_text_fade_centered(kso_canvas_t *c, int cx, int y,
                                    const char *text, int level) {
    draw_text_fade(c, cx - kso_text_width(text) / 2, y, text, level);
}

static const char *const SPRITES[4][3] = {
    { " /\\_/\\", "( o.o )", " > ^ < " },       /* 0 cat */
    { " .---. ", "(o) (o)", " |vvv| " },        /* 1 skull */
    { " >(..)<", " /|||\\ ", "  | |  " },       /* 2 invader */
    { "(\\/)(\\/)", "  (oo)  ", "   )(   " }   /* 3 butterfly */
};

/* One-shot entrance clock: resets whenever the layer or press count changes,
   so the cascade replays on every event and then holds. */
static struct {
    uint32_t presses;
    uint32_t ms;
    uint8_t layer;
    uint8_t primed;
} gal;

static uint32_t gal_age(const kso_state_t *s) {
    uint32_t presses = s->left_presses + s->right_presses;
    if (gal.primed == 0u || gal.layer != s->layer || gal.presses != presses) {
        gal.primed = 1u;
        gal.layer = s->layer;
        gal.presses = presses;
        gal.ms = s->now_ms;
    }
    return s->now_ms - gal.ms;
}

/* Eased 0..256 progress for sprite row i, or -1 while its 100 ms stagger
   slot is still pending. */
static int row_progress(uint32_t age, int i) {
    uint32_t start = (uint32_t)i * GAL_STAGGER_MS;
    if (age < start) return -1;
    uint32_t t = age - start;
    if (t > GAL_ROW_MS) t = GAL_ROW_MS;
    return ease_out((int)(t * 256u / GAL_ROW_MS));
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int idx = (int)(s->layer % 4u);
    uint32_t age = gal_age(s);

    kso_draw_text_centered(c, 32, 4, "GALLERY", true);

    /* Anticipation: the header rule retracts 2 px for 100 ms, then eases
       back out over 200 ms as the cascade begins. */
    int rule_w = 56;
    if (age < 100u) {
        rule_w = 52;
    } else if (age < 300u) {
        int p = ease_out((int)((age - 100u) * 256u / 200u));
        rule_w = 52 + (p * 4) / 256;
    }
    kso_hline(c, 32 - rule_w / 2, 14, rule_w, true);

    /* Hero: sprite rows cascade in — 100 ms stagger, ease-out slide up 4 px
       with a Bayer-dithered fade. */
    for (int i = 0; i < 3; i++) {
        int p = row_progress(age, i);
        if (p < 0) continue;
        int dy = ((256 - p) * 4) / 256;
        int level = (p * 16) / 256;
        draw_text_fade_centered(c, 32, 28 + i * 12 + dy, SPRITES[idx][i], level);
    }

    /* Layer pips: active one filled; dips 1 px on the anticipation beat. */
    int pip_dip = (age < 100u) ? 1 : 0;
    for (int i = 0; i < 4; i++) {
        int py = 72 + ((i == idx) ? pip_dip : 0);
        if (i == idx) kso_fill_round_rect(c, 22 + i * 6, py, 5, 5, 2, true);
        else kso_rect(c, 22 + i * 6, py, 5, 5, true);
    }

    /* Layer tag "L<n> <name>", truncated to 10 chars. Follow-through: it
       lands 100 ms after the last sprite row settles (rows end at 600 ms,
       tag runs 700..900 ms). */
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

    uint32_t tag_start = 2u * GAL_STAGGER_MS + GAL_ROW_MS + GAL_TAG_DELAY_MS;
    if (age >= tag_start) {
        uint32_t t = age - tag_start;
        if (t > GAL_SETTLE_MS) t = GAL_SETTLE_MS;
        int p = ease_out((int)(t * 256u / GAL_SETTLE_MS));
        draw_text_fade_centered(c, 32, 92 + ((256 - p) * 2) / 256, row,
                                (p * 16) / 256);
    }

    kso_draw_text_centered(c, 32, 112, "ASCII ART", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int idx = (int)((s->layer + 2u) % 4u);
    uint32_t age = gal_age(s);

    /* Support: speech bubble drops in first (0..300 ms) on an ease-out
       curve with a Bayer fade — it clears the stage for the hero sprite. */
    if (age < 300u || 1) {
        uint32_t t = age;
        if (t > 300u) t = 300u;
        int p = ease_out((int)(t * 256u / 300u));
        int dy = ((256 - p) * 3) / 256;
        int level = (p * 16) / 256;
        if (level > 0) {
            /* bubble outline + tail, faded as a group via per-pixel test */
            int bx = 6, by = 6 + dy, bw = 52, bh = 24;
            for (int x = bx; x < bx + bw; x++) {
                if (fade_hit(x, by, level)) kso_px(c, x, by, true);
                if (fade_hit(x, by + bh - 1, level)) kso_px(c, x, by + bh - 1, true);
            }
            for (int y = by; y < by + bh; y++) {
                if (fade_hit(bx, y, level)) kso_px(c, bx, y, true);
                if (fade_hit(bx + bw - 1, y, level)) kso_px(c, bx + bw - 1, y, true);
            }
            kso_line(c, 18, 30 + dy, 14, 38 + dy, level >= 16);
            kso_line(c, 24, 30 + dy, 15, 38 + dy, level >= 16);
            const char *key = s->last_key[0] ? s->last_key : "...";
            draw_text_fade(c, 9 + (46 - kso_text_width(key)) / 2, 14 + dy, key, level);
        }
    }

    /* Hero: the other sprite variant cascades in, staggered 100 ms per row,
       starting 100 ms after the bubble so support leads and hero follows. */
    for (int i = 0; i < 3; i++) {
        int p = row_progress(age > 100u ? age - 100u : 0u, i);
        if (age < 100u || p < 0) continue;
        int dy = ((256 - p) * 4) / 256;
        int level = (p * 16) / 256;
        draw_text_fade_centered(c, 32, 52 + i * 12 + dy, SPRITES[idx][i], level);
    }

    /* Follow-through: variant tag lands 100 ms after the last row settles. */
    uint32_t tag_start = 100u + 2u * GAL_STAGGER_MS + GAL_ROW_MS + GAL_TAG_DELAY_MS;
    if (age >= tag_start) {
        uint32_t t = age - tag_start;
        if (t > GAL_SETTLE_MS) t = GAL_SETTLE_MS;
        int p = ease_out((int)(t * 256u / GAL_SETTLE_MS));
        char tag[3];
        tag[0] = 'V';
        tag[1] = (char)('0' + idx + 1);
        tag[2] = '\0';
        draw_text_fade_centered(c, 32, 94 + ((256 - p) * 2) / 256, tag,
                                (p * 16) / 256);
    }

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 112, lname, 0u, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
