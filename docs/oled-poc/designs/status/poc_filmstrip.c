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
 */
#include "oled_canvas.h"

#define FILM_WINDOW_X 6
#define FILM_WINDOW_W 52
#define FILM_PAUSE_MS 900u
#define FILM_STEP_MS 65u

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

/* Scale the crisp 5x7 digits without leaving the integer domain. */
static void draw_scaled_u8(kso_canvas_t *c, int cx, int y,
                           uint8_t value, int scale) {
    char buf[4];
    int start = format_u8(buf, value);
    int len = 3 - start;
    int x = cx - ((len * 6 - 1) * scale) / 2;

    for (int i = 0; i < len; i++) {
        const uint8_t *glyph = KSO_FONT_5X7[(unsigned char)buf[start + i] - 32u];
        for (int col = 0; col < 5; col++) {
            for (int row = 0; row < 7; row++) {
                if ((glyph[col] & (uint8_t)(1u << row)) != 0u) {
                    kso_fill_rect(c, x + col * scale, y + row * scale,
                                  scale, scale, true);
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

    /* Solid film edges with dark square sprocket holes. */
    kso_fill_rect(c, 2, 12, 60, 9, true);
    kso_fill_rect(c, 2, 73, 60, 9, true);
    int transport = (kso_sin32(s->now_ms / 100u) * 3) / 127;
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
    int scale = s->layer < 10u ? 5 : (s->layer < 100u ? 4 : 3);
    draw_scaled_u8(c, 32, 128 - 7 * scale, s->layer, scale);
}

/* Inactive mods are punched rings; active mods fill the whole hole. */
static void draw_punch_hole(kso_canvas_t *c, int cx, int cy, bool active) {
    kso_fill_circle(c, cx, cy, 4, true);
    if (!active) kso_fill_circle(c, cx, cy, 2, false);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    const char *key = s->last_key[0] ? s->last_key : "-";
    uint32_t elapsed_ms = film_elapsed(s, name);

    kso_rect(c, 1, 1, 62, 126, true);
    kso_draw_text_centered(c, 32, 5, "NOW LOADED", true);

    /* A bright load head travels over a dashed metadata bus. */
    for (int x = 5; x <= 58; x += 3) kso_px(c, x, 15, true);
    int scan_x = 5 + ((kso_sin32(s->now_ms / 110u + 8u) + 127) * 46) / 254;
    kso_fill_rect(c, scan_x, 13, 8, 5, true);

    kso_draw_text_centered(c, 32, 20, "MODS", true);
    for (int i = 0; i < 4; i++) {
        int cx = 10 + i * 15;
        bool active = (s->mods & MOD_BITS[i]) != 0u;
        draw_punch_hole(c, cx, 34, active);
        kso_draw_text_centered(c, cx, 41, MOD_LABELS[i], true);
    }

    kso_hline(c, 4, 50, 56, true);
    kso_draw_text_centered(c, 32, 53, "LOCKS", true);
    for (int i = 0; i < 4; i++) {
        int y = 63 + i * 10;
        bool active = (s->locks & LOCK_BITS[i]) != 0u;
        if (active) kso_fill_rect(c, 4, y, 56, 9, true);
        else kso_rect(c, 4, y, 56, 9, true);
        kso_draw_text_centered(c, 32, y + 1, LOCK_NAMES[i], !active);
    }

    /* The most recent key is the last frame on the metadata strip. */
    kso_rect(c, 4, 105, 56, 20, true);
    kso_draw_text_centered(c, 32, 107, "LAST KEY", true);
    kso_draw_marquee_centered(c, FILM_WINDOW_X, FILM_WINDOW_W, 116,
                              key, elapsed_ms, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
