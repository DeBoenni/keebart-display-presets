// Animation: always
/*
 * PoC 14 — "Radar" (OLED 64x128, Sofle Choc Pro).
 *
 * Always mode: 10 fps while awake. A contact radar that reads only now_ms and
 * wpm, so one state always paints one frame. The beam steps through 32
 * positions per turn at 100 ms per step (quantized to the frame grid) and
 * every contact cools behind it.
 *
 * Left:  three range rings, a dotted crosshair, the sweep with a comet tail
 *        and four contacts whose weight follows the angle to the beam.
 * Right: a four-row track list with live range bars, the range label, WPM.
 *
 * Motion: the beam rotation and track-list scan are continuous loops and
 *         stay linear per spec (the one sanctioned use of linear). HERO =
 *         beam + fresh contact return (5 px cross on the beat); SUPPORT =
 *         cooling contacts (Bayer-dithered density falloff over 1200 ms
 *         instead of three binary tiers) and the hot-row marker (breathing
 *         dither underline); TEXTURE = range-bar sine wobble. All durations
 *         are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Contact cooling and the hot-row marker fade via 4x4 Bayer ordered
 * dithering. The beam rotation is a continuous loop and stays linear per
 * spec. All durations are multiples of 100 ms.
 */
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

#define RADAR_CX 32
#define RADAR_CY 64
#define SWEEP_STEPS 32u          /* 32 angles per turn, one per 100 ms */
#define SWEEP_MS 100u            /* quantized to the 100 ms frame grid */
#define TRACK_ROWS 4u

/* Bearing in sweep steps (0..31) and range in px for the four contacts.
   The ranges sit between the rings so a return never hides in ring ink. */
static const uint8_t CONTACTS[4][2] = {
    {11u, 22u}, {21u, 12u}, {3u, 20u}, {27u, 4u},
};

/* Range-bar baseline per track; wpm and a slow wave ride on top of it. */
static const uint8_t TRACK_RANGE[4] = {18u, 34u, 52u, 9u};

/* Fixed-width decimal digits, no printf: `count` digits plus a terminator. */
static void fmt_num(char *buf, unsigned value, int count) {
    for (int i = count; i > 0; i--) {
        buf[i - 1] = (char)('0' + value % 10u);
        value /= 10u;
    }
    buf[count] = '\0';
}

/* Circle outline only: midpoint walk, eight mirrored pixels per step, no fill. */
static void ring(kso_canvas_t *c, int r) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        kso_px(c, RADAR_CX + x, RADAR_CY + y, true);
        kso_px(c, RADAR_CX + y, RADAR_CY + x, true);
        kso_px(c, RADAR_CX - y, RADAR_CY + x, true);
        kso_px(c, RADAR_CX - x, RADAR_CY + y, true);
        kso_px(c, RADAR_CX - x, RADAR_CY - y, true);
        kso_px(c, RADAR_CX - y, RADAR_CY - x, true);
        kso_px(c, RADAR_CX + y, RADAR_CY - x, true);
        kso_px(c, RADAR_CX + x, RADAR_CY - y, true);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

/* Dotted axes; the eight pixels around the origin stay clear for the beam. */
static void crosshair(kso_canvas_t *c) {
    for (int x = 2; x < 62; x += 3) {
        if (x < 29 || x > 35) kso_px(c, x, RADAR_CY, true);
    }
    for (int y = 18; y < 106; y += 3) {
        if (y < 61 || y > 67) kso_px(c, RADAR_CX, y, true);
    }
}

/* Beam plus three trail arcs; cos is sin shifted by 8 of 32 steps. */
static void sweep(kso_canvas_t *c, uint32_t phase) {
    for (unsigned back = 0; back < 4u; back++) {
        uint32_t p = (phase + SWEEP_STEPS - back) & (SWEEP_STEPS - 1u);
        int dx = kso_sin32(p + 8u);
        int dy = kso_sin32(p);
        int tip = 26 - (int)back * 4;      /* older trail lines pull inward */
        int root = 4 + (int)back * 5;      /* and start further out of the hub */
        kso_line(c, RADAR_CX + dx * root / 127, RADAR_CY + dy * root / 127,
                 RADAR_CX + dx * tip / 127, RADAR_CY + dy * tip / 127, true);
    }
}

/* Steps the beam is ahead of a bearing; 0 means the beam is on the contact. */
static unsigned sweep_lag(uint32_t phase, unsigned bearing) {
    return (phase + SWEEP_STEPS - bearing) & (SWEEP_STEPS - 1u);
}

/* Contacts at fixed polar positions, brightened by beam proximity. */
static void contacts(kso_canvas_t *c, uint32_t phase) {
    for (unsigned i = 0; i < 4u; i++) {
        unsigned bearing = CONTACTS[i][0];
        int r = (int)CONTACTS[i][1];
        int x = RADAR_CX + kso_sin32(bearing + 8u) * r / 127;
        int y = RADAR_CY + kso_sin32(bearing) * r / 127;
        unsigned lag = sweep_lag(phase, bearing);
        /* Bayer-dithered cooling: return density falls smoothly over the
         * 1200 ms behind the beam instead of three binary brightness tiers;
         * a stale return keeps one pixel as an anchor. */
        int op = lag < 12u ? (int)((12u - lag) * 16u / 12u) : 0;
        if (op <= 0) {
            kso_px(c, x, y, true);
            continue;
        }
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                if (dither_on(x + dx, y + dy, op)) kso_px(c, x + dx, y + dy, true);
            }
        }
        if (lag == 0u) {
            /* fresh return on the beat: full 5 px cross (the hero flash) */
            kso_px(c, x - 2, y, true);
            kso_px(c, x + 2, y, true);
            kso_px(c, x, y - 2, true);
            kso_px(c, x, y + 2, true);
        }
    }
}

/* One track row: id, a 29 px range bar and the range as two digits. */
static void track_row(kso_canvas_t *c, const kso_state_t *s, unsigned row,
                      int y, unsigned hot) {
    char id[3] = {'T', (char)('1' + (int)row), '\0'};
    char num[4];
    int value = (int)TRACK_RANGE[row] + (int)s->wpm / 4
              + kso_sin32(s->now_ms / 140u + row * 8u) * 3 / 127;
    if (value < 1) value = 1;
    if (value > 99) value = 99;
    fmt_num(num, (unsigned)value, 2);

    if (row == hot) {
        /* hot row marker: breathing Bayer-dithered underline instead of a
         * hard inverse block, so the scan glides rather than strobes */
        int op = 8 + (kso_sin32(s->now_ms / 100u) + 127) * 8 / 254;
        for (int k = 0; k < 13; k++) {
            if (dither_on(2 + k, y + 9, op)) kso_px(c, 2 + k, y + 9, true);
        }
    }
    kso_draw_text(c, 2, y, id, true);
    kso_rect(c, 16, y, 29, 7, true);
    kso_fill_rect(c, 17, y + 1, value * 27 / 99, 5, true);
    kso_draw_text(c, 48, y, num, true);
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    char num[4];
    uint32_t phase = (s->now_ms / SWEEP_MS) & (SWEEP_STEPS - 1u);
    crosshair(c);
    ring(c, 26);
    ring(c, 17);
    ring(c, 8);
    kso_px(c, RADAR_CX, RADAR_CY, true);
    sweep(c, phase);
    contacts(c, phase);
    kso_draw_text_centered(c, 32, 4, "RADAR", true);
    /* beam angle in degrees: 32 steps per turn means 11.25 degrees per step */
    fmt_num(num, (unsigned)((int)phase * 45 / 4), 3);
    kso_draw_text_centered(c, 22, 114, "SWEEP", true);
    kso_draw_text(c, 40, 114, num, true);
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    char num[4];
    unsigned hot = (s->now_ms / 700u) % TRACK_ROWS;   /* the list scans itself */
    int range = 40 + (int)s->wpm / 3;

    if (range > 99) range = 99;
    kso_draw_text_centered(c, 32, 4, "TRACKS", true);
    for (unsigned i = 0; i < TRACK_ROWS; i++) {
        track_row(c, s, i, 20 + (int)i * 20, hot);
    }
    kso_hline(c, 2, 98, 60, true);
    kso_draw_text(c, 2, 102, "RNG", true);
    fmt_num(num, (unsigned)range, 2);
    kso_draw_text(c, 24, 102, num, true);
    kso_draw_text(c, 2, 114, "WPM", true);
    fmt_num(num, s->wpm, 3);
    kso_draw_text(c, 24, 114, num, true);
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
