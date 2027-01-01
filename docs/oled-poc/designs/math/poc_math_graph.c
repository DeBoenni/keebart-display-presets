// Animation: always
/*
 * PoC 918 — "Math Graph" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: a function plotter. Every ~2.5 s (from now_ms) the plotted
 * function f morphs among SIN (kso_sin32), SQR (sum of three odd harmonics
 * divided by 3), SAW (phase ramp) and ABS (|sin| stretched to full range),
 * and the curve scrolls horizontally with time. The pixel amplitude scales
 * with wpm. Every frame is pure integer arithmetic on (state, now_ms).
 *
 * Left:  cartesian field with axes and tick marks, y = f(x) drawn across
 *        all 64 px, plus a 4-pip morph indicator at the bottom.
 * Right: the numeric derivative f(x+1)-f(x) of the current function on its
 *        own zero-centred field, the function name, and an "AMP nn" readout.
 *
 * Motion: function changes are 300 ms eased morphs — old and new samples
 *   are blended per column with ease-in-out, so the HERO curve flows into
 *   the next shape instead of cutting. ANTICIPATION: during the last 100 ms
 *   of each slot the amplitude flattens 1 px (counter-move before the
 *   morph). FOLLOW-THROUGH: the function-name label settles 400 ms in (one
 *   frame after the morph lands). SUPPORT stagger: the morph pips re-fill
 *   100 ms apart after each change, each with a Bayer fade-in. TEXTURE: the
 *   axis ticks breathe through the Bayer matrix on a 6.4 s loop; the
 *   horizontal scroll keeps its linear loop (continuous ambient motion,
 *   one phase step per 100 ms frame). All beats quantized to 100 ms.
 */
#include "oled_canvas.h"

#define MORPH_MS  2500u   /* one function per morph slot */
#define XFADE_MS  300u    /* eased blend between functions */
#define SETTLE_MS 400u    /* label settles one frame after the morph */
#define SCROLL_MS 100u    /* phase scroll: 100 ms per phase step (1 frame) */
#define AXIS_Y    57      /* left half: x-axis row */
#define DAXIS_Y   56      /* right half: zero line of the derivative */
#define D_SCALE   38      /* derivative half-height in px */

/* --- Motion kit (docs/oled-poc/MOTION_SPEC.md): sine-table easing and
 * Bayer-4 ordered dithering for 1-bit fades. px_fade only SETS pixels. */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

/* t in [0,256] -> [0,256], decelerating into rest (enters, landings). */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 8) / 256;
    int frac = (t * 8) % 256;
    int s0 = kso_sin32((uint32_t)ph);
    int s1 = kso_sin32((uint32_t)ph + 1u);
    return ((s0 + ((s1 - s0) * frac) / 256) * 256) / 127;
}

/* t in [0,256] -> [0,256], symmetric slow-start/slow-end (repositions).
 * (1 - cos(pi*t))/2 on the 32-step table: cos(p) = sin(p + 8). */
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    /* interpolated between table entries so long ramps stay smooth at 10 fps */
    int ph = (t * 16) / 256;
    int frac = (t * 16) % 256;
    int s0 = kso_sin32((uint32_t)ph + 8u);
    int s1 = kso_sin32((uint32_t)ph + 9u);
    int s = s0 + ((s1 - s0) * frac) / 256;
    return 128 - (s * 128) / 127;
}

/* Bayer-dithered pixel: level 0..16 fakes opacity on the 1-bit panel. */
static void px_fade(kso_canvas_t *c, int x, int y, int level) {
    if (level <= 0) return;
    if (level >= 16 || BAYER4[((y & 3) << 2) | (x & 3)] < level) kso_px(c, x, y, true);
}

static const char *const FN_NAME[4] = { "SIN", "SQR", "SAW", "ABS" };

/* f(phase) for morph index idx, phase q in [0,31]; result in [-128,127]. */
static int fn_eval(int idx, int q) {
    switch (idx) {
    case 1:   /* SQR: three odd harmonics summed, divided by 3 */
        return (kso_sin32((uint32_t)q)
              + kso_sin32((uint32_t)(3 * q))
              + kso_sin32((uint32_t)(5 * q))) / 3;
    case 2:   /* SAW: phase ramp, wraps from +120 down to -128 */
        return q * 8 - 128;
    case 3: { /* ABS: |sin| stretched back to the full range */
        int s = kso_sin32((uint32_t)q);
        if (s < 0) s = -s;
        return s * 2 - 127;
    }
    default:  /* SIN */
        return kso_sin32((uint32_t)q);
    }
}

/* Eased morph blend: old and new samples mixed per column with `mix`
 * (0..256, ease-in-out) so the curve flows between shapes. */
static int fn_blend(int idx, int prev_idx, int mix, int q) {
    int f = fn_eval(idx, q);
    if (mix < 256) {
        int fo = fn_eval(prev_idx, q);
        f = (fo * (256 - mix) + f * mix) / 256;
    }
    return f;
}

/* Shared per-frame morph state. */
struct morph_state {
    int idx;
    int prev_idx;
    int mix;
    int t_in;
    int amp;
};

static void morph_at(const kso_state_t *s, struct morph_state *ms) {
    ms->idx = (int)((s->now_ms / MORPH_MS) % 4u);
    ms->prev_idx = (ms->idx + 3) % 4;
    ms->t_in = (int)(s->now_ms % MORPH_MS);
    ms->mix = 256;
    if (ms->t_in < (int)XFADE_MS) {
        ms->mix = ease_in_out((ms->t_in * 256) / (int)XFADE_MS);
    }
    /* pixel amplitude; wpm drives intensity, never the layout */
    int a = 8 + (int)s->wpm / 4;
    if (a > 44) a = 44;
    /* anticipation: flatten 1 px during the last 100 ms before a morph */
    if (ms->t_in >= (int)(MORPH_MS - 100u)) a -= 1;
    ms->amp = a;
}

/* Axes plus tick marks for a field spanning x 0..63, y top..bot. Axes stay
 * solid (anchor); ticks breathe through Bayer (TEXTURE). */
static void field_axes(kso_canvas_t *c, int cy, int top, int bot, int tlevel) {
    kso_vline(c, 32, top, bot - top + 1, true);
    kso_hline(c, 0, cy, (int)KSO_WIDTH, true);
    for (int x = 8; x < (int)KSO_WIDTH; x += 8) {
        for (int j = 0; j < 5; j++) px_fade(c, x, cy - 2 + j, tlevel);
    }
    for (int y = top + 8; y < bot; y += 8) {
        for (int i = 0; i < 5; i++) px_fade(c, 30 + i, y, tlevel);
    }
}

static void draw_u32(kso_canvas_t *c, int x, int y, uint32_t v) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (v == 0u) { kso_draw_text(c, x, y, "0", true); return; }
    while (v > 0u && i > 0) {
        buf[--i] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    kso_draw_text(c, x, y, buf + i, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    struct morph_state ms;
    morph_at(s, &ms);
    int t   = (int)((s->now_ms / SCROLL_MS) & 31u);
    int tlevel = 10 + (kso_sin32(s->now_ms / 200u) * 4) / 127;   /* 6..14 */

    kso_draw_text_centered(c, 32, 1, "f(x)", true);
    field_axes(c, AXIS_Y, 10, 104, tlevel);

    /* plot y = f(x) across all 64 px, connected column to column; during a
     * morph the samples are blended with ease-in-out (HERO flow) */
    int prev_y = AXIS_Y;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int q = (x + t) & 31;
        int f = fn_blend(ms.idx, ms.prev_idx, ms.mix, q);
        int y = AXIS_Y - (f * ms.amp) / 127;
        if (x == 0) kso_px(c, 0, y, true);
        else kso_line(c, x - 1, prev_y, x, y, true);
        prev_y = y;
    }

    /* morph pips: SUPPORT stagger — they re-fill 100 ms apart after each
     * change, each with a Bayer fade-in on its first frame */
    for (int i = 0; i < 4; i++) {
        int x0 = 16 + i * 9;
        int fill_t = 100 + i * 100;
        if (i <= ms.idx && ms.t_in >= fill_t) {
            int lvl = 16;
            if (ms.t_in - fill_t < 100) {
                lvl = (ease_out((ms.t_in - fill_t) * 256 / 100) * 16) / 256;
            }
            for (int yy = 0; yy < 6; yy++) {
                for (int xx = 0; xx < 6; xx++) {
                    px_fade(c, x0 + xx, 110 + yy, lvl);
                }
            }
        } else {
            kso_rect(c, x0, 110, 6, 6, true);
        }
    }
    kso_draw_text_centered(c, 32, 120, "MORPH", true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    struct morph_state ms;
    morph_at(s, &ms);
    int t   = (int)((s->now_ms / SCROLL_MS) & 31u);
    int tlevel = 10 + (kso_sin32(s->now_ms / 200u + 8u) * 4) / 127;

    /* follow-through: the name settles one frame after the morph lands */
    int idx_shown = (ms.t_in < (int)SETTLE_MS) ? ms.prev_idx : ms.idx;
    kso_draw_text_centered(c, 32, 1, FN_NAME[idx_shown], true);
    field_axes(c, DAXIS_Y, 12, 100, tlevel);

    /* numeric derivative d(x) = f(x+1) - f(x), plotted across 64 px */
    int prev_y = DAXIS_Y;
    for (int x = 0; x < (int)KSO_WIDTH; x++) {
        int q0 = (x + t) & 31;
        int q1 = (x + 1 + t) & 31;
        int d = fn_blend(ms.idx, ms.prev_idx, ms.mix, q1)
              - fn_blend(ms.idx, ms.prev_idx, ms.mix, q0);
        int y = DAXIS_Y - (d * D_SCALE) / 256;
        if (x == 0) kso_px(c, 0, y, true);
        else kso_line(c, x - 1, prev_y, x, y, true);
        prev_y = y;
    }

    kso_hline(c, 2, 104, 60, true);
    kso_draw_text_centered(c, 32, 108, "f'(x)", true);
    kso_draw_text(c, 4, 118, "AMP", true);
    draw_u32(c, 28, 118, (uint32_t)ms.amp);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
