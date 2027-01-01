// Animation: balanced
/*
 * PoC 932 — "Layer Name Filmstrip" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, 2 fps after 10 s idle, and sleep after
 * 60 s (redraw pacing belongs to the host). A long layer name pauses for
 * 900 ms after a layer/name change, then scrolls only when it exceeds its
 * window. A tiny per-half change epoch is retained because the ABI provides
 * no layer-change timestamp; all other pixels derive from the current snapshot.
 *
 * Left:  a perforated film frame with sine-driven sprocket transport, the
 *        clipped layer-name marquee, a transport-linked frame counter, and
 *        a large bottom-aligned layer number.
 * Right: a "NOW LOADED" metadata card with a sine-driven load scanner,
 *        modifier punched holes, named lock stamps, and last_key in the
 *        final frame.
 *
 * Motion: ease-out family for every entrance; linear only inside the
 *         continuous transport/scanner loops (per spec for loops).
 *         Hero:    the big layer digit — on each layer change it slides up
 *                  4 px into place on an ease-out over 300 ms with a Bayer
 *                  fade-in, while the sprocket transport holds still for the
 *                  first 100 ms (anticipation beat) before resuming.
 *         Support: modifier punch holes fill on a 100 ms stagger (hole
 *                  shrinks shut on an ease-out over 200 ms); lock stamps
 *                  wipe left-to-right on the same stagger rhythm; the load
 *                  scanner drags a Bayer-dithered ghost trail.
 *         Texture: the sprocket transport and scanner sine loops.
 *         Follow-through: the last-key frame scrolls on the press-age clock,
 *                  so it settles after the layer card has landed.
 *         All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

#define FILM_WINDOW_X 6
#define FILM_WINDOW_W 52
#define FILM_PAUSE_MS 900u
#define FILM_STEP_MS 65u

#define FILM_DIGIT_MS   300u
#define FILM_HOLD_MS    100u
#define FILM_STAGGER_MS 100u
#define FILM_POP_MS     200u

/* 4x4 Bayer matrix for 1-bit fades (MOTION_SPEC.md). */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Bayer-dithered pixel test for fade level 0..16 (16 = fully solid). */
static bool fade_hit(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < level;
}

/* t in [0,256] -> eased [0,256]: fast start, gentle settle (spec ease-out). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}

/* The SDK marquee uses the same 900 ms pause and 65 ms/pixel transport. */
typedef struct {
    uint32_t name_hash;
    uint32_t changed_ms;
    uint8_t layer;
    bool valid;
} film_track_t;

static film_track_t film_tracks[2];

static const uint8_t MOD_BITS[4] = {
    KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
};
static const char MOD_LABELS[4][3] = { "CT", "SH", "AL", "GU" };
static const uint8_t LOCK_BITS[4] = {
    KSO_LOCK_NUM, KSO_LOCK_CAPS, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
};
static const char LOCK_NAMES[4][10] = { "NUM", "CAPS", "SCROLL", "CAPS WORD" };

/* Stable name identity lets a renamed layer restart the pause as well. */
static uint32_t film_name_hash(const char *name) {
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 32 && name[i] != '\0'; i++) {
        hash ^= (uint8_t)name[i];
        hash *= 16777619u;
    }
    return hash;
}

/* Return milliseconds since this half last loaded a different layer/name. */
static uint32_t film_elapsed(const kso_state_t *s, const char *name) {
    film_track_t *track = &film_tracks[s->is_left ? 1u : 0u];
    uint32_t hash = film_name_hash(name);
    if (!track->valid || track->layer != s->layer || track->name_hash != hash) {
        track->valid = true;
        track->layer = s->layer;
        track->name_hash = hash;
        track->changed_ms = s->now_ms;
    }
    return s->now_ms - track->changed_ms;
}

/* Deterministic per-layer starting frame, using the PoC hash convention. */
static uint32_t film_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

static void draw_frame_counter(kso_canvas_t *c, const kso_state_t *s,
                               const char *name, uint32_t elapsed_ms) {
    uint32_t frame = film_hash((uint32_t)s->layer + 1u);
    if (kso_text_width(name) > FILM_WINDOW_W && elapsed_ms > FILM_PAUSE_MS) {
        frame += (elapsed_ms - FILM_PAUSE_MS) / FILM_STEP_MS;
    }
    frame %= 1000u;

    char text[6];
    text[0] = 'F';
    text[1] = ' ';
    text[2] = (char)('0' + (frame / 100u) % 10u);
    text[3] = (char)('0' + (frame / 10u) % 10u);
    text[4] = (char)('0' + frame % 10u);
    text[5] = '\0';
    kso_draw_text_centered(c, 32, 59, text, true);
}

/* Format 0..255 without leading zeroes; return the first digit's index. */
static int format_u8(char buf[4], uint8_t value) {
    int i = 3;
    buf[i--] = '\0';
    do {
        buf[i--] = (char)('0' + value % 10u);
        value = (uint8_t)(value / 10u);
    } while (value != 0u);
    return i + 1;
}

/* Scale the crisp 5x7 digits without leaving the integer domain.
 * level 0..16 gates every pixel through the Bayer dither for the fade-in. */
static void draw_scaled_u8(kso_canvas_t *c, int cx, int y,
                           uint8_t value, int scale, int level) {
    char buf[4];
    int start = format_u8(buf, value);
    int len = 3 - start;
    int x = cx - ((len * 6 - 1) * scale) / 2;

    for (int i = 0; i < len; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)buf[start + i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((glyph[col] & (uint8_t)(1u << row)) != 0u) {
                    for (int sy = 0; sy < scale; sy++) {
                        for (int sx = 0; sx < scale; sx++) {
                            int px = x + col * scale + sx;
                            int py = y + row * scale + sy;
                            if (fade_hit(px, py, level)) kso_px(c, px, py, true);
                        }
                    }
                }
            }
        }
        x += 6 * scale;
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    uint32_t elapsed_ms = film_elapsed(s, name);

    kso_draw_text_centered(c, 32, 1, "LAYER FILM", true);
    kso_rect(c, 1, 11, 62, 72, true);

    /* Solid film edges with dark square sprocket holes. The transport holds
     * still for the first 100 ms after a change (anticipation beat), then
     * resumes its slow sine loop (texture). */
    kso_fill_rect(c, 2, 12, 60, 9, true);
    kso_fill_rect(c, 2, 73, 60, 9, true);
    int transport = elapsed_ms < FILM_HOLD_MS
                  ? 0 : (kso_sin32(s->now_ms / 100u) * 3) / 127;
    for (int i = 0; i < 7; i++) {
        int x = 5 + i * 8 + transport;
        kso_fill_rect(c, x, 15, 3, 3, false);
        kso_fill_rect(c, x, 76, 3, 3, false);
    }

    /* The name is clipped to the gate and scrolls only when too wide. */
    kso_rect(c, 4, 31, 56, 22, true);
    kso_draw_marquee_centered(c, FILM_WINDOW_X, FILM_WINDOW_W, 38,
                              name, elapsed_ms, true);
    draw_frame_counter(c, s, name, elapsed_ms);
    kso_hline(c, 4, 69, 56, true);

    kso_draw_text_centered(c, 32, 85, "LAYER", true);
    /* Hero: the big layer digit slides up 4 px with a Bayer fade over
     * 300 ms after each layer change. */
    int scale = s->layer < 10u ? 5 : (s->layer < 100u ? 4 : 3);
    int dy = 0;
    int level = 16;
    if (elapsed_ms < FILM_DIGIT_MS) {
        int p = ease_out((int)(elapsed_ms * 256u / FILM_DIGIT_MS));
        dy = ((256 - p) * 4) / 256;
        level = (p * 16) / 256;
    }
    draw_scaled_u8(c, 32, 128 - 7 * scale + dy, s->layer, scale, level);
}

/* Inactive mods are punched rings; active mods fill the whole hole.
 * frac 0..256 shrinks the hole shut on an ease-out (staggered pop-in). */
static void draw_punch_hole(kso_canvas_t *c, int cx, int cy, int frac) {
    kso_fill_circle(c, cx, cy, 4, true);
    int hole = 2 - (2 * frac) / 256;
    if (hole > 0) kso_fill_circle(c, cx, cy, hole, false);
}

/* Group-change clocks for the staggered mod/lock pop-ins. base holds the
 * group value from before the change so only newly-active items animate. */
static struct {
    uint8_t mods, mods_base;
    uint8_t locks, locks_base;
    uint32_t mods_ms, locks_ms;
    uint8_t primed;
} fl;

static void fl_update(const kso_state_t *s) {
    if (fl.primed == 0u) {
        fl.mods = s->mods; fl.mods_base = s->mods;
        fl.locks = s->locks; fl.locks_base = s->locks;
        fl.mods_ms = s->now_ms; fl.locks_ms = s->now_ms;
        fl.primed = 1u;
        return;
    }
    if (fl.mods != s->mods) {
        fl.mods_base = fl.mods;
        fl.mods = s->mods;
        fl.mods_ms = s->now_ms;
    }
    if (fl.locks != s->locks) {
        fl.locks_base = fl.locks;
        fl.locks = s->locks;
        fl.locks_ms = s->now_ms;
    }
}

/* frac for group item i: newly-active items pop in on their 100 ms stagger
 * slot over 200 ms; everything else snaps to its settled state. */
static int fl_frac(uint8_t now_bits, uint8_t base_bits, uint8_t bit,
                   uint32_t age, int i) {
    bool on = (now_bits & bit) != 0u;
    if (!on) return 0;
    bool is_new = (base_bits & bit) == 0u;
    if (!is_new || age >= 500u) return 256;
    uint32_t start = (uint32_t)i * FILM_STAGGER_MS;
    if (age < start) return 0;
    uint32_t t = age - start;
    if (t >= FILM_POP_MS) return 256;
    return ease_out((int)(t * 256u / FILM_POP_MS));
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "-";
    uint32_t elapsed_ms = film_elapsed(s, name);

    kso_rect(c, 1, 1, 62, 126, true);
    kso_draw_text_centered(c, 32, 5, "NOW LOADED", true);

    /* A bright load head travels over a dashed metadata bus, dragging a
     * Bayer-dithered ghost trail at its previous positions (texture). */
    for (int x = 5; x <= 58; x += 3) kso_px(c, x, 15, true);
    for (int k = 3; k >= 1; k--) {
        uint32_t past = s->now_ms - (uint32_t)k * 100u;
        int tx = 5 + ((kso_sin32(past / 100u + 8u) + 127) * 46) / 254;
        int lvl = 12 - k * 4;
        for (int dx = 0; dx < 8; dx++) {
            for (int dy = 0; dy < 5; dy++) {
                if (fade_hit(tx + dx, 13 + dy, lvl)) kso_px(c, tx + dx, 13 + dy, true);
            }
        }
    }
    /* The scanner also holds for the first 100 ms after a load (the same
     * anticipation beat as the sprocket transport), then resumes. */
    uint32_t scan_clock = elapsed_ms < FILM_HOLD_MS ? 0u : s->now_ms;
    int scan_x = 5 + ((kso_sin32(scan_clock / 100u + 8u) + 127) * 46) / 254;
    kso_fill_rect(c, scan_x, 13, 8, 5, true);

    kso_draw_text_centered(c, 32, 20, "MODS", true);
    fl_update(s);
    uint32_t mage = s->now_ms - fl.mods_ms;
    for (int i = 0; i < 4; i++) {
        int cx = 10 + i * 15;
        int frac = fl_frac(s->mods, fl.mods_base, MOD_BITS[i], mage, i);
        draw_punch_hole(c, cx, 34, frac);
        kso_draw_text_centered(c, cx, 41, MOD_LABELS[i], true);
    }

    kso_hline(c, 4, 50, 56, true);
    kso_draw_text_centered(c, 32, 53, "LOCKS", true);
    uint32_t lage = s->now_ms - fl.locks_ms;
    for (int i = 0; i < 4; i++) {
        int y = 63 + i * 10;
        int frac = fl_frac(s->locks, fl.locks_base, LOCK_BITS[i], lage, i);
        if (frac <= 0) {
            kso_rect(c, 4, y, 56, 9, true);
            kso_draw_text_centered(c, 32, y + 1, LOCK_NAMES[i], true);
        } else if (frac >= 256) {
            kso_fill_rect(c, 4, y, 56, 9, true);
            kso_draw_text_centered(c, 32, y + 1, LOCK_NAMES[i], false);
        } else {
            /* newly-active stamp wipes left-to-right on an ease-out */
            kso_rect(c, 4, y, 56, 9, true);
            kso_fill_rect(c, 4, y, (56 * frac) / 256, 9, true);
            kso_draw_text_centered(c, 32, y + 1, LOCK_NAMES[i], true);
        }
    }

    /* The most recent key is the last frame on the metadata strip. It
     * scrolls on the press-age clock, so it settles after the layer card
     * has landed (follow-through). */
    kso_rect(c, 4, 105, 56, 20, true);
    kso_draw_text_centered(c, 32, 107, "LAST KEY", true);
    uint32_t page = s->now_ms - s->last_press_ms;
    bool have_press = s->last_press_ms != 0u && page <= 0x7fffffffu;
    kso_draw_marquee_centered(c, FILM_WINDOW_X, FILM_WINDOW_W, 116,
                              key, have_press ? page : 0u, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
