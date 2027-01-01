// Animation: balanced
/*
 * PoC 54 — "Cantina Band" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while active, ~2 fps after 10 s idle, and sleep
 * after 60 s. Every frame is derived from the state snapshot; no simulation
 * state is retained. WPM and recent typing set a shared beat and excitement.
 *
 * Left:  three original geometric creature masks on a tiny stage. A
 *        long-necked horn player sways, a round drummer alternates arms,
 *        and a tall thin singer rocks. Hashed eighth notes rise and fade;
 *        a little crowd bobs harder as typing excites the band.
 * Right: the "band-o-matic" with eight beat-driven EQ bars, a CANTINA LIVE
 *        marquee, and a tip jar whose twelve pips fill with left presses.
 *
 * Motion: ease-out on rising eighth notes (fast launch, gentle drift up)
 * with Bayer-dithered fade in the last 400ms of each note's cycle. Hero =
 * the band trio (sine sway/bob on the shared beat — already organic).
 * Support = EQ bars with 100ms staggered ignition per bar (bottom-up) and
 * tip-jar pips filling with 100ms stagger (cap 500ms). Texture = crowd bob
 * (low-amplitude sine). Note fade upgraded from 3 discrete glyphs to
 * continuous Bayer dither. All durations quantized to 100ms.
 */
#include "oled_canvas.h"

#define CANTINA_MAX_DRIVE 120
#define CANTINA_STAGE_Y 108
#define CANTINA_EQ_MAX 11
#define NOTE_FADE_MS 400u
#define TIP_STAGGER_MS 100u

/* ---- Motion utilities (MOTION_SPEC.md): easing + Bayer dither ---- */

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256]: fast start, gentle settle (enters/landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

/* Bayer-dithered pixel test: on if threshold < opacity (0..16). */
static bool dither_px(int x, int y, int opacity) {
    return (int)BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

/* Deterministic 8-bit hash for note placement and EQ phase offsets. */
static uint32_t cantina_hash(uint32_t n) {
    return (n * 2654435761u + 97u) >> 24;
}

/* Original 10x14 masks, row-major MSB-first 1bpp (two bytes per row). */
static const uint8_t HORN_MASK[28] = {
    0x21, 0x00, 0x21, 0x00, 0x1E, 0x00, 0x3F, 0x00,
    0x7F, 0x80, 0x6D, 0x80, 0x7F, 0x80, 0x3F, 0x00,
    0x1E, 0x00, 0x0C, 0x00, 0x0E, 0x00, 0x06, 0x00,
    0x07, 0x00, 0x03, 0x00
};

static const uint8_t DRUM_MASK[28] = {
    0x1E, 0x00, 0x3F, 0x00, 0x7F, 0x80, 0xFF, 0xC0,
    0xCC, 0xC0, 0xFF, 0xC0, 0xED, 0xC0, 0xFF, 0xC0,
    0x73, 0x80, 0x3F, 0x00, 0x1E, 0x00, 0x0C, 0x00,
    0x0C, 0x00, 0x0C, 0x00
};

static const uint8_t SINGER_MASK[28] = {
    0x12, 0x00, 0x1E, 0x00, 0x3F, 0x00, 0x7F, 0x80,
    0xDE, 0xC0, 0xDE, 0xC0, 0x7F, 0x80, 0x3F, 0x00,
    0x1E, 0x00, 0x0C, 0x00, 0x0C, 0x00, 0x0C, 0x00,
    0x0C, 0x00, 0x0C, 0x00
};

/* Original eighth-note glyph; fade is Bayer-dithered at draw time. */
static const uint8_t NOTE_FULL[7] = {
    0x38, 0x20, 0x20, 0x20, 0x20, 0x60, 0xE0
};

static bool recently_typed(const kso_state_t *s) {
    return s->last_press_ms != 0u &&
           s->now_ms - s->last_press_ms < 1400u;
}

/* Typing drive 0..120: WPM plus a temporary recent-press boost. */
static int drive_of(const kso_state_t *s) {
    uint32_t wpm = s->wpm > 120u ? 120u : (uint32_t)s->wpm;
    int drive = (int)wpm;
    if (recently_typed(s)) drive += 30;
    if (drive > CANTINA_MAX_DRIVE) drive = CANTINA_MAX_DRIVE;
    return drive;
}

/* Faster typing shortens the shared beat: 640 ms down to 280 ms. */
static uint32_t beat_period(int drive) {
    return 640u - (uint32_t)drive * 3u;
}

static uint32_t beat_phase(uint32_t now_ms, uint32_t period) {
    return ((now_ms % period) * 32u) / period;
}

/* Unsigned decimal, no padding. */
static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) {
        kso_draw_text(c, x, y, "0", true);
        return;
    }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

/* Four notes on staggered hashed cycles. Motion: vertical rise eases out
 * (fast launch, gentle drift); the final 400ms fades via Bayer dither on the
 * full glyph instead of stepping through three discrete fade masks. */
static void draw_notes(kso_canvas_t *c, uint32_t now_ms, uint32_t period) {
    uint32_t cycle = period * 4u;
    for (uint32_t i = 0; i < 4u; i++) {
        uint32_t h = cantina_hash(i + 13u);
        uint32_t offset = (h * cycle) >> 8;
        uint32_t age = (now_ms + offset) % cycle;
        uint32_t p = (age * 32u) / cycle + i * 5u;
        int sway = (kso_sin32(p) * 3) / 127;
        int x = 5 + (int)i * 15 + (int)(h & 3u) + sway;
        /* Ease-out on vertical rise: note launches fast, drifts up slowly. */
        int rise_p = (int)(age * 256u / cycle);
        int y = 52 - (ease_out(rise_p) * 38) / 256;
        /* Bayer fade over the final NOTE_FADE_MS of the cycle. */
        int opacity = 16;
        if (age > cycle - NOTE_FADE_MS) {
            opacity = 16 - (int)((age - (cycle - NOTE_FADE_MS)) * 16u / NOTE_FADE_MS);
        }
        /* Blit the full glyph, then Bayer-thin it during fade. */
        for (int row = 0; row < 7; row++) {
            uint8_t bits = NOTE_FULL[row];
            for (int col = 0; col < 5; col++) {
                if ((bits & (uint8_t)(0x80u >> col)) == 0u) continue;
                int px = x + col;
                int py = y + row;
                if (dither_px(px, py, opacity)) kso_px(c, px, py, true);
            }
        }
    }
}

/* Long neck and a geometric brass horn; the head sways on the shared beat. */
static void draw_horn_player(kso_canvas_t *c, uint32_t phase) {
    int sway = (kso_sin32(phase + 3u) * 4) / 127;
    int bob = (kso_sin32(phase * 2u) * 2) / 127;
    int hx = 6 + sway;
    int hy = 45 + bob;
    int body_y = 87 + bob / 2;

    kso_fill_round_rect(c, 6, body_y, 13, CANTINA_STAGE_Y - body_y, 4, true);
    kso_fill_rect(c, 9, body_y + 5, 7, 9, false);
    kso_line(c, 12, body_y, hx + 4, hy + 9, true);
    kso_line(c, 13, body_y, hx + 5, hy + 9, true);
    kso_blit_mask(c, hx, hy, 10, 14, HORN_MASK, true);

    kso_line(c, hx + 7, hy + 12, hx + 15, hy + 8, true);
    kso_line(c, hx + 7, hy + 13, hx + 15, hy + 9, true);
    kso_vline(c, hx + 11, hy + 7, 4, true);
    kso_vline(c, hx + 13, hy + 6, 4, true);
    kso_fill_circle(c, hx + 17, hy + 7, 3, true);
    kso_fill_circle(c, hx + 17, hy + 7, 1, false);
}

/* Round drummer: opposite sine halves alternate the two sticking arms. */
static void draw_drummer(kso_canvas_t *c, uint32_t phase) {
    int bob = (kso_sin32(phase + 8u) * 2) / 127;
    int hy = 59 + bob;
    int body_y = 77 + bob;
    int drum_y = 95 + bob / 2;
    int left_lift = kso_sin32(phase) > 0 ? 5 : 0;
    int right_lift = kso_sin32(phase + 16u) > 0 ? 5 : 0;
    int left_hand_y = body_y + 10 - left_lift;
    int right_hand_y = body_y + 10 - right_lift;

    kso_fill_round_rect(c, 24, body_y, 17, CANTINA_STAGE_Y - body_y, 7, true);
    kso_vline(c, 28, body_y + 5, 11, false);
    kso_vline(c, 36, body_y + 5, 11, false);
    kso_line(c, 32, body_y, 32, hy + 13, true);
    kso_blit_mask(c, 27, hy, 10, 14, DRUM_MASK, true);

    kso_fill_round_rect(c, 24, drum_y, 17, CANTINA_STAGE_Y - drum_y, 2, true);
    kso_fill_rect(c, 26, drum_y + 2, 13, CANTINA_STAGE_Y - drum_y - 4, false);
    kso_line(c, 26, drum_y + 2, 38, CANTINA_STAGE_Y - 3, true);
    kso_line(c, 38, drum_y + 2, 26, CANTINA_STAGE_Y - 3, true);

    kso_line(c, 25, body_y + 4, 28, left_hand_y, true);
    kso_line(c, 28, left_hand_y, 30, drum_y + 1, true);
    kso_line(c, 39, body_y + 4, 36, right_hand_y, true);
    kso_line(c, 36, right_hand_y, 34, drum_y + 1, true);
}

/* Tall thin singer: side-to-side rock, waving arm, and a tiny microphone. */
static void draw_singer(kso_canvas_t *c, uint32_t phase, int drive) {
    int rock = (kso_sin32(phase + 8u) * 3) / 127;
    int bob = (kso_sin32(phase * 2u + 8u) * 2) / 127;
    int x = 48 + rock;
    int y = 47 + bob;
    int shoulder_y = y + 16;
    int hip_x = 53 - rock / 2;
    int hip_y = 99 + bob / 2;
    int excitement = drive / 10;
    int wave = ((kso_sin32(phase + 4u) + 127) * (2 + excitement / 2)) / 254;

    kso_line(c, hip_x - 2, hip_y, hip_x - 4, CANTINA_STAGE_Y - 1, true);
    kso_line(c, hip_x + 2, hip_y, hip_x + 4, CANTINA_STAGE_Y - 1, true);
    kso_line(c, x + 5, y + 13, x + 5, shoulder_y, true);
    kso_line(c, x + 2, shoulder_y, hip_x - 3, hip_y, true);
    kso_line(c, x + 7, shoulder_y, hip_x + 3, hip_y, true);
    kso_hline(c, hip_x - 3, hip_y, 7, true);

    kso_line(c, x + 2, shoulder_y + 2, x - 4, shoulder_y + 8 - wave, true);
    kso_line(c, x - 4, shoulder_y + 8 - wave, x - 6, shoulder_y + 4 - wave, true);
    kso_line(c, x + 7, shoulder_y + 2, x + 11, shoulder_y + 7, true);
    kso_blit_mask(c, x, y, 10, 14, SINGER_MASK, true);
    kso_line(c, x + 11, shoulder_y + 7, x + 9, y + 12, true);
    kso_fill_circle(c, x + 9, y + 11, 2, true);
    kso_px(c, x + 9, y + 11, false);
}

/* Five foreground fans; higher drive means larger bobs and raised arms. */
static void draw_crowd(kso_canvas_t *c, uint32_t phase, uint32_t beat, int drive) {
    int excitement = drive / 10;
    int amplitude = 1 + excitement / 3;
    for (int i = 0; i < 5; i++) {
        uint32_t p = phase + (uint32_t)i * 5u +
                     (((beat + (uint32_t)i) & 1u) * 16u);
        int lift = ((kso_sin32(p) + 127) * amplitude) / 254;
        int x = 7 + i * 12;
        int y = 116 - lift;
        kso_fill_circle(c, x, y, 2, true);
        kso_px(c, x - 1, y, false);
        kso_px(c, x + 1, y, false);
        if (excitement > 5) {
            int arm = ((kso_sin32(p + 8u) + 127) * 3) / 254;
            kso_line(c, x - 2, y + 2, x - 4, y - arm, true);
            kso_line(c, x + 2, y + 2, x + 4, y - arm, true);
        }
    }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    int drive = drive_of(s);
    uint32_t period = beat_period(drive);
    uint32_t phase = beat_phase(s->now_ms, period);
    uint32_t beat = s->now_ms / period;

    kso_draw_text_centered(c, 32, 2, "ON STAGE", true);
    draw_notes(c, s->now_ms, period);
    draw_horn_player(c, phase);
    draw_drummer(c, phase);
    draw_singer(c, phase, drive);

    kso_hline(c, 0, CANTINA_STAGE_Y, 64, true);
    for (int i = 0; i < 6; i++) {
        uint32_t p = phase + (uint32_t)i * 5u;
        kso_px(c, 7 + i * 10, 110, kso_sin32(p) > -80);
    }
    draw_crowd(c, phase, beat, drive);
    kso_draw_text(c, 2, 121, "WPM", true);
    draw_u32(c, 26, 121, s->wpm);
}

/* Eight segmented meters, each with a hashed phase and alternating beat. */
static void draw_eq(kso_canvas_t *c, int drive, uint32_t phase, uint32_t beat) {
    kso_hline(c, 4, 77, 56, true);
    for (int i = 0; i < 8; i++) {
        uint32_t h = cantina_hash((uint32_t)i + 31u);
        uint32_t p = phase + (h & 7u) +
                     (((beat + (uint32_t)i) & 1u) * 16u);
        int swing = ((kso_sin32(p) + 127) * (2 + drive / 30)) / 254;
        int level = 1 + (drive * 5) / CANTINA_MAX_DRIVE + swing;
        int x = 5 + i * 7;
        if (level > CANTINA_EQ_MAX) level = CANTINA_EQ_MAX;
        for (int j = 0; j < level; j++) {
            kso_fill_rect(c, x, 73 - j * 4, 5, 3, true);
        }
        kso_hline(c, x + 1, 71 - (level - 1) * 4, 3, true);
    }
}

/* One pip per left press, up to twelve; empty pips remain as single pixels.
 * Motion: newly filled pips pop in with 100ms stagger (cap 500ms) and a
 * 100ms ease-out scale-up (1px -> 2px radius) rather than binary appearance. */
static void draw_tip_jar(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t presses = s->left_presses;
    int filled = presses >= 12u ? 12 : (int)presses;
    uint32_t age = s->last_press_ms != 0u
        ? s->now_ms - s->last_press_ms : UINT32_MAX;
    kso_hline(c, 19, 84, 26, true);
    kso_vline(c, 21, 85, 2, true);
    kso_vline(c, 42, 85, 2, true);
    kso_round_rect(c, 15, 87, 34, 27, 4, true);
    kso_draw_text_centered(c, 32, 90, "TIPS", true);
    for (int i = 0; i < 12; i++) {
        int x = 22 + (i % 6) * 4;
        int y = 102 + (i / 6) * 7;
        if (i < filled) {
            /* Stagger: most recently filled pip eases in over 100ms. */
            bool is_newest = (i == filled - 1) && age < TIP_STAGGER_MS;
            int r = is_newest
                ? 1 + (ease_out((int)(age * 256u / TIP_STAGGER_MS)) > 128 ? 1 : 0)
                : 1;
            kso_fill_circle(c, x, y, r, true);
        } else {
            kso_px(c, x, y, true);
        }
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    int drive = drive_of(s);
    uint32_t period = beat_period(drive);
    uint32_t phase = beat_phase(s->now_ms, period);
    uint32_t beat = s->now_ms / period;

    kso_round_rect(c, 0, 0, 64, 13, 3, true);
    kso_draw_marquee_centered(c, 2, 60, 3, "CANTINA LIVE", s->now_ms, true);
    kso_round_rect(c, 2, 16, 60, 64, 3, true);
    kso_draw_text_centered(c, 32, 20, "BEAT", true);
    draw_eq(c, drive, phase, beat);
    draw_tip_jar(c, s);
    kso_draw_text(c, 2, 121, "WPM", true);
    draw_u32(c, 26, 121, s->wpm);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
