// Animation: balanced
/*
 * PoC 209 — "VN Dialogue Box" (OLED 64x128, Sofle Choc Pro).
 *
 * Visual-novel dialogue: a notched window at the bottom of the half with
 * a name plate, typewriter text reveal and a blinking continue cursor.
 * Lines rotate on a slow clock; reveal speed scales with wpm.
 *
 * Left:  window with name plate = layer_name, rotating narrator lines,
 *        scene pips in the header.
 * Right: same window with speaker plate "YOU", text built from last_key,
 *        twinkling header stars and WPM digits; reveal speed scales with wpm.
 *
 * Motion: easing family is accelerate (ease_in) for the outgoing line fade,
 * decelerate (ease_out) for the cursor fade-in and pip pings, symmetric
 * (ease_in_out) for the star twinkle pulse.
 * HERO  = the line transition on the 6000 ms window clock:
 *         0-400 ms   follow-through: the previous line lingers and
 *                    dither-fades out (ease_in) through the 4x4 Bayer gate
 *         400-500 ms empty window (the eye rests between lines)
 *         500+ ms    the new line types in, one char per step (300 ms at
 *                    rest down to 100 ms at high wpm, quantized to 100 ms
 *                    frames)
 *         line end   the continue cursor appears one frame (100 ms) after
 *                    the line finishes typing (follow-through), fading in
 *                    200 ms ease-out, then blinks on a 300 ms cycle
 * SUPPORT = the scene pips: the active pip fills solid; the others carry a
 *           dithered ping staggered 100 ms per pip (300 ms span, inside
 *           the 500 ms cap), igniting ease-out and decaying ease-in.
 * TEXTURE = the header stars: 600 ms twinkle cycles staggered 100 ms per
 *           star, density pulsing 0..16..0 through ease_in_out.
 * All beats are multiples of 100 ms; the line crossfade is the one wow
 * moment.
 */
#include "oled_canvas.h"

#define VN_LINE_MS 6000u
#define VN_ROWS 6
#define VN_COLS 9

static const char *VN_LINES[4] = {
    "the cursor blinks. the board hums. a key waits in the dark.",
    "every press is a small wave on the glass sea of the desk.",
    "the room leans in. your fingers tell it a quiet story.",
    "type on. the night is long and the keeb is warm."
};

/* --- Motion toolkit (docs/oled-poc/MOTION_SPEC.md) --------------------- */
/* 4x4 Bayer threshold matrix: pixel (x,y) is lit at opacity `level` (0..16)
   when BAYER4[(y&3)*4 + (x&3)] < level. Simulated opacity on 1-bit. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* Easing on the 32-step sine table; t in [0,256] maps to [0,256]. */
static int ease_out(int t) {          /* decelerate into rest: fade-ins */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)(t / 32)) * 256) / 127;
}

static int ease_in(int t) {           /* accelerate away: fade-outs */
    return 256 - ease_out(256 - t);
}

static int ease_in_out(int t) {       /* symmetric slow ends: pulses */
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return 128 - (kso_sin32((uint32_t)(t / 16) + 8u) * 128) / 127;
}

/* Ordered-dither gate: is pixel (x,y) lit at opacity level 0..16? */
static bool dither_px(int x, int y, int level) {
    if (level <= 0) return false;
    if (level >= 16) return true;
    return BAYER4[((y & 3) << 2) + (x & 3)] < (uint8_t)level;
}

/* ms per revealed character, quantized to 100 ms frames: 300 ms at rest
   down to 100 ms at wpm >= 68. */
static uint32_t vn_step(uint8_t wpm) {
    uint32_t step = 300u - (uint32_t)(wpm / 34u) * 100u;
    return step < 100u ? 100u : step;
}

/* Window outline with 3 px corner notches. */
static void notched_box(kso_canvas_t *c, int x, int y, int w, int h) {
    int n = 3;
    kso_hline(c, x + n, y, w - 2 * n, true);
    kso_hline(c, x + n, y + h - 1, w - 2 * n, true);
    kso_vline(c, x, y + n, h - 2 * n, true);
    kso_vline(c, x + w - 1, y + n, h - 2 * n, true);
    kso_line(c, x, y + n, x + n, y, true);
    kso_line(c, x + w - 1 - n, y, x + w - 1, y + n, true);
    kso_line(c, x, y + h - 1 - n, x + n, y + h - 1, true);
    kso_line(c, x + w - 1 - n, y + h - 1, x + w - 1, y + h - 1 - n, true);
}

/* Filled name plate with knocked-out text. */
static void name_plate(kso_canvas_t *c, int x, int y, const char *name) {
    int w = kso_text_width(name);
    int pw = w + 8;
    if (pw < 16) pw = 16;
    kso_fill_round_rect(c, x, y, pw, 11, 3, true);
    kso_draw_text(c, x + 4, y + 2, name, false);
}

/* Blinking down-triangle continue cursor with a dithered fade-in: appears
 * at `fade_start` ms into the line window, ramps 200 ms ease-out, then
 * blinks on a 300 ms cycle (status blinker). */
static void continue_cursor(kso_canvas_t *c, int x, int y, uint32_t now_ms,
                            uint32_t local, uint32_t fade_start) {
    if (local < fade_start) return;
    if (((now_ms / 300u) & 1u) != 0u) return;       /* blink gate */
    uint32_t el = local - fade_start;
    int density = el < 200u ? (ease_out((int)(el * 256u / 200u)) * 16) / 256 : 16;
    if (dither_px(x, y, density)) kso_px(c, x, y, true);
    for (int i = -1; i <= 1; i++)
        if (dither_px(x + i, y + 1, density)) kso_px(c, x + i, y + 1, true);
    for (int i = -2; i <= 2; i++)
        if (dither_px(x + i, y + 2, density)) kso_px(c, x + i, y + 2, true);
}

/* Reveal the first `shown` chars of text inside the window, wrapping,
 * through a Bayer density gate (dithered crossfades). */
static void typewriter(kso_canvas_t *c, const char *text, int shown, int density) {
    int i = 0;
    for (const char *p = text; *p; p++, i++) {
        int row = i / VN_COLS;
        if (row >= VN_ROWS || i >= shown) break;
        int x = 5 + (i % VN_COLS) * 6, y = 77 + row * 8;
        unsigned char u = (unsigned char)*p;
        if (u < 32u || u > 126u) u = '?';
        const uint8_t *cols = KSO_FONT_5X7[u - 32u];
        for (int col = 0; col < 5; col++) {
            uint8_t bits = cols[col];
            for (int r = 0; r < 7; r++) {
                if ((bits & (uint8_t)(1u << r)) && dither_px(x + col, y + r, density))
                    kso_px(c, x + col, y + r, true);
            }
        }
    }
}

/* Chars revealed on the current line: typing starts 500 ms into the window
 * (after the previous line's follow-through fade) and advances one char
 * per vn_step() ms. */
static int reveal_count(uint32_t local, uint8_t wpm) {
    if (local < 500u) return 0;
    return (int)((local - 500u) / vn_step(wpm));
}

static void draw_wpm3(kso_canvas_t *c, int x, int y, uint8_t wpm) {
    char n[4] = {
        (char)('0' + (wpm / 100u) % 10u),
        (char)('0' + (wpm / 10u) % 10u),
        (char)('0' + wpm % 10u),
        '\0'
    };
    kso_draw_text(c, x, y, n, true);
}

/* Truncate src into buf (cap chars + NUL). */
static void trunc8(char *buf, const char *src, int cap) {
    int i = 0;
    for (; src[i] && i < cap; i++) buf[i] = src[i];
    buf[i] = '\0';
}

/* Continue-cursor fade start: one frame (100 ms) after the line finishes
 * typing (follow-through), clamped so it always appears late in the window. */
static uint32_t cursor_fade_start(const char *line, uint8_t wpm) {
    int len = (int)strlen(line);
    if (len > VN_ROWS * VN_COLS) len = VN_ROWS * VN_COLS;
    uint32_t at = 500u + (uint32_t)len * vn_step(wpm) + 100u;
    return at > 5000u ? 5000u : at;
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t local = s->now_ms % VN_LINE_MS;
    uint32_t idx = (s->now_ms / VN_LINE_MS) % 4u;
    const char *line = VN_LINES[idx];

    /* header: scene pips; the active pip is solid, the others carry a
       dithered ping staggered 100 ms per pip (ignite ease-out, decay
       ease-in, 200 ms each) */
    kso_draw_text(c, 2, 4, "SCENE", true);
    for (uint32_t i = 0; i < 4u; i++) {
        int x = 36 + (int)i * 6;
        if (i == idx) {
            kso_fill_rect(c, x, 4, 4, 4, true);
            continue;
        }
        kso_rect(c, x, 4, 4, 4, true);
        if (local >= i * 100u && local < i * 100u + 200u) {
            uint32_t el = local - i * 100u;
            int density = el < 100u
                ? (ease_out((int)(el * 256u / 100u)) * 16) / 256
                : ((256 - ease_in((int)((el - 100u) * 256u / 100u))) * 16) / 256;
            for (int j = 1; j < 3; j++)
                for (int k = 1; k < 3; k++)
                    if (dither_px(x + k, 4 + j, density)) kso_px(c, x + k, 4 + j, true);
        }
    }

    /* name plate = layer name */
    char buf[9];
    trunc8(buf, s->layer_name[0] ? s->layer_name : "NARRATOR", 8);
    name_plate(c, 6, 63, buf);

    notched_box(c, 2, 72, 60, 54);

    /* follow-through: the previous line lingers and dither-fades out
       (ease_in) over the first 400 ms of the window */
    if (local < 400u) {
        int density = 16 - (ease_in((int)(local * 256u / 400u)) * 16) / 256;
        typewriter(c, VN_LINES[(idx + 3u) % 4u], VN_ROWS * VN_COLS, density);
    }
    typewriter(c, line, reveal_count(local, s->wpm), 16);
    continue_cursor(c, 56, 119, s->now_ms, local, cursor_fade_start(line, s->wpm));
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t local = s->now_ms % VN_LINE_MS;

    /* header: WPM + twinkling stars (600 ms cycles staggered 100 ms per
       star, density pulsing 0..16..0 through ease_in_out) */
    kso_draw_text(c, 2, 4, "WPM", true);
    draw_wpm3(c, 26, 4, s->wpm);
    for (int i = 0; i < 3; i++) {
        uint32_t sl = (s->now_ms - (uint32_t)i * 100u) % 600u;
        int tri = (int)(sl < 300u ? sl * 256u / 300u : (600u - sl) * 256u / 300u);
        int density = (ease_in_out(tri) * 16) / 256;
        int x = 50 + i * 6;
        if (dither_px(x, 5, density)) kso_px(c, x, 5, true);
        if (density >= 12) {                       /* full star arms */
            kso_px(c, x - 1, 5, true);
            kso_px(c, x + 1, 5, true);
            kso_px(c, x, 4, true);
            kso_px(c, x, 6, true);
        }
    }

    /* speaker plate */
    name_plate(c, 6, 63, "YOU");

    /* text built from last_key */
    char buf[64];
    const char *parts[3];
    parts[0] = "you hit '";
    parts[1] = s->last_key[0] ? s->last_key : "-";
    parts[2] = "' - the room leaned in and the LEDs blinked once.";
    int i = 0;
    for (int p = 0; p < 3; p++) {
        for (const char *q = parts[p]; *q && i < 62; q++) buf[i++] = *q;
    }
    buf[i] = '\0';

    notched_box(c, 2, 72, 60, 54);

    /* same transition choreography as the left half: the current text
       dither-fades out over the first 400 ms, then retypes from 500 ms */
    if (local < 400u) {
        int density = 16 - (ease_in((int)(local * 256u / 400u)) * 16) / 256;
        typewriter(c, buf, VN_ROWS * VN_COLS, density);
    }
    typewriter(c, buf, reveal_count(local, s->wpm), 16);
    continue_cursor(c, 56, 119, s->now_ms, local, cursor_fade_start(buf, s->wpm));
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
