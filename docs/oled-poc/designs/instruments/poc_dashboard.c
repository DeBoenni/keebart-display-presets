// Animation: balanced
/*
 * PoC — "Analog Dashboard" (OLED 64x128, Sofle Choc Pro).
 *
 * Balanced mode: ~10 fps while typing, ~2 fps idle. No persistent state at
 * all: every pixel is a pure function of (state, now_ms), so frames diff
 * cleanly and a now_ms back-jump needs no healing.
 *
 * Left:  0..150 WPM gauge, semicircular rail centred on (32,26): 10-WPM
 *        ticks, a thick outer band plus extra 5-WPM minor ticks past 100
 *        WPM (redline), a needle that kicks and settles with a damped sine
 *        driven by ms since the last press, a 3x digital readout, lock
 *        warning lamps (CAPS/NUM/SCR/WRD) and four modifier chips
 *        (CTL/SFT/ALT/GUI), all captioned in a 3x5 micro font so four
 *        labels fit one 64-px row.
 * Right: six boxed odometer cards of total keypresses (the ones card rolls
 *        up for 800 ms after a press), L/R split bars, an 8-mark layer dial
 *        with a pointer caret that shares the kick-settle swing, and a
 *        last-key echo box that flashes inverse on its press.
 *
 * Motion: easing family = ease-out (odometer roll, 800 ms) plus a damped
 *         sine kick-settle on the needle and layer pointer. HERO = gauge
 *         needle kick; SUPPORT = odometer roll, mod chips (Bayer-dithered
 *         fade-in, staggered 100 ms per chip), last-key echo (dithered ghost
 *         fade); TEXTURE = none beyond the static rail. Anticipation: the
 *         first 100 ms of each kick is a counter-swing opposite the main
 *         swing. All durations are multiples of 100 ms.
 */
#include "oled_canvas.h"

/* --- Motion language (docs/oled-poc/MOTION_SPEC.md) -----------------------
 * Ease-out drives the odometer roll; the needle/pointer use a damped sine
 * kick with a 100 ms anticipation counter-swing. Fades use 4x4 Bayer ordered
 * dithering. All durations are multiples of 100 ms.
 */
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    return (kso_sin32((uint32_t)((t * 8) / 256)) * 256) / 127;
}

static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

static bool dither_on(int x, int y, int opacity) {
    return BAYER4[(y & 3) * 4 + (x & 3)] < opacity;
}

static uint8_t db_prev_mods;   /* last seen modifier bitmask */
static uint32_t db_mods_ms;    /* when the mod bitmask last changed */

#define DB_MAX_WPM  150
#define DB_CX       32
#define DB_CY       26
#define DB_ROLL_MS  800u

/* 3x5 micro captions for lamps and chips: {width, columns}, bit r = row r. */
static const char DB_LETTERS[] = "ACDFGILMNPRSTUW";
static const uint8_t DB_MICRO[15][6] = {
    {3, 0x1E, 0x05, 0x1E, 0,    0   },  /* A */
    {3, 0x1F, 0x11, 0x11, 0,    0   },  /* C */
    {3, 0x1F, 0x11, 0x0E, 0,    0   },  /* D */
    {3, 0x1F, 0x05, 0x01, 0,    0   },  /* F */
    {3, 0x1F, 0x11, 0x1D, 0,    0   },  /* G */
    {3, 0x00, 0x1F, 0x00, 0,    0   },  /* I */
    {3, 0x1F, 0x10, 0x10, 0,    0   },  /* L */
    {4, 0x1F, 0x06, 0x06, 0x1F, 0   },  /* M */
    {4, 0x1F, 0x02, 0x04, 0x1F, 0   },  /* N */
    {3, 0x1F, 0x07, 0x05, 0,    0   },  /* P */
    {3, 0x1F, 0x05, 0x1F, 0,    0   },  /* R */
    {3, 0x12, 0x15, 0x09, 0,    0   },  /* S */
    {3, 0x01, 0x1F, 0x01, 0,    0   },  /* T */
    {3, 0x1F, 0x10, 0x1F, 0,    0   },  /* U */
    {5, 0x0F, 0x18, 0x10, 0x18, 0x0F},  /* W */
};

static int db_micro_glyph(char ch) {
    for (int i = 0; DB_LETTERS[i]; i++)
        if (DB_LETTERS[i] == ch) return i;
    return -1;
}

static int db_micro_width(const char *s) {
    int w = 0;
    for (int i = 0; s[i]; i++) {
        int g = db_micro_glyph(s[i]);
        if (g >= 0) w += DB_MICRO[g][0] + 1;
    }
    return w > 0 ? w - 1 : 0;
}

static void db_micro_text(kso_canvas_t *c, int x, int y, const char *s, bool on) {
    for (int i = 0; s[i]; i++) {
        int g = db_micro_glyph(s[i]);
        if (g < 0) { x += 4; continue; }
        for (int col = 0; col < DB_MICRO[g][0]; col++)
            for (int row = 0; row < 5; row++)
                if (DB_MICRO[g][col + 1] & (uint8_t)(1u << row))
                    kso_px(c, x + col, y + row, on);
        x += DB_MICRO[g][0] + 1;
    }
}

/* Interpolated sine: n is angle in 1/16ths of a sin-table step, 0..256 = 0..180 deg. */
static int db_sinf(int n) {
    int i = n >> 4, f = n & 15;
    return (kso_sin32((uint32_t)i) * (16 - f) + kso_sin32((uint32_t)(i + 1)) * f) / 16;
}

/* Point on the gauge at angle n (0 = full scale, right; 256 = zero, left). */
static void db_point(int n, int r, int *x, int *y) {
    *x = DB_CX + r * db_sinf(n + 128) / 127;   /* cos via 90-degree phase lead */
    *y = DB_CY - r * db_sinf(n) / 127;
}

static int db_wpm_n(int wpm) { return (DB_MAX_WPM - wpm) * 256 / DB_MAX_WPM; }

/* Smooth arc from angle n0 to n1 at radius r. */
static void db_arc(kso_canvas_t *c, int n0, int n1, int r) {
    int x0, y0, x1, y1;
    db_point(n0, r, &x0, &y0);
    for (int k = 1; k <= 24; k++) {
        db_point(n0 + (n1 - n0) * k / 24, r, &x1, &y1);
        kso_line(c, x0, y0, x1, y1, true);
        x0 = x1; y0 = y1;
    }
}

static void db_tick(kso_canvas_t *c, int n, int r_in) {
    int x0, y0, x1, y1;
    db_point(n, r_in, &x0, &y0);
    db_point(n, 23, &x1, &y1);
    kso_line(c, x0, y0, x1, y1, true);
}

/* Wrap-safe ms since the last press; huge when there has never been one. */
static uint32_t db_since(const kso_state_t *s) {
    return s->last_press_ms != 0u ? s->now_ms - s->last_press_ms : 0xFFFFFFFFu;
}

/* Damped settling kick: a sine of press age, decaying over 1200 ms. Every
 * press makes the needle and the dial pointer swing, then settle.
 * Anticipation: the first 100 ms is a small counter-swing in the opposite
 * direction before the main swing develops. */
static int db_kick(uint32_t since) {
    if (since < 100u) return -kso_sin32(since / 12u) / 64;
    int amp = since < 1200u ? (int)((1200u - since) / 100u) : 0;
    return kso_sin32(since / 30u) * amp / 127;
}

/* 5x7 text scaled k times, centred on cx. */
static void db_digits(kso_canvas_t *c, int cx, int y, const char *s, int k) {
    int x = cx - kso_text_width(s) * k / 2;
    for (int i = 0; s[i]; i++, x += 6 * k) {
        const uint8_t *g = KSO_FONT_5X7[(unsigned char)s[i] - 32u];
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if (g[col] & (uint8_t)(1u << row))
                    kso_fill_rect(c, x + col * k, y + row * k, k, k, true);
    }
}

/* One 5x7 digit clipped to the window [x0..x1] x [y0..y1]. */
static void db_digit_win(kso_canvas_t *c, char d, int x, int y,
                         int x0, int x1, int y0, int y1) {
    const uint8_t *g = KSO_FONT_5X7[(unsigned char)d - 32u];
    for (int col = 0; col < 5; col++)
        for (int row = 0; row < 7; row++)
            if (g[col] & (uint8_t)(1u << row)) {
                int px = x + col, py = y + row;
                if (px >= x0 && px <= x1 && py >= y0 && py <= y1)
                    kso_px(c, px, py, true);
            }
}

static void render_left(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = db_since(s);
    int wpm = s->wpm > DB_MAX_WPM ? DB_MAX_WPM : (int)s->wpm;

    /* Rail, redline band (thick outer arc from 100 WPM to full scale), ticks. */
    int red = db_wpm_n(100);
    db_arc(c, red, 256, 24);
    db_arc(c, red, 256, 25);
    db_arc(c, 0, 256, 23);
    for (int w = 0; w <= DB_MAX_WPM; w += 10)
        db_tick(c, db_wpm_n(w), w > 100 ? 16 : 18);
    for (int w = 105; w < DB_MAX_WPM; w += 10)   /* denser redline minors */
        db_tick(c, db_wpm_n(w), 20);

    /* Needle: kicked by each press, swings and settles (damped sine). */
    int n = db_wpm_n(wpm) + db_kick(since);
    if (n < 0) n = 0;
    int nx, ny;
    db_point(n, 17, &nx, &ny);
    kso_line(c, DB_CX, DB_CY, nx, ny, true);
    kso_fill_circle(c, DB_CX, DB_CY, 2, true);
    kso_draw_text_centered(c, 8, 28, "0", true);
    kso_draw_text_centered(c, 55, 28, "150", true);

    /* Digital readout under the gauge. */
    char txt[4];
    int ti = 0;
    if (wpm >= 100) txt[ti++] = (char)('0' + wpm / 100);
    if (wpm >= 10) txt[ti++] = (char)('0' + wpm / 10 % 10);
    txt[ti++] = (char)('0' + wpm % 10);
    txt[ti] = '\0';
    db_digits(c, 32, 37, txt, 3);
    kso_draw_text_centered(c, 32, 61, "WPM", true);
    kso_hline(c, 2, 71, 60, true);

    /* Lock warning lamps: small rect + micro label, lit (filled) when set. */
    static const uint8_t lock_bit[4] = {
        KSO_LOCK_CAPS, KSO_LOCK_NUM, KSO_LOCK_SCROLL, KSO_LOCK_CAPS_WORD
    };
    static const char *const lock_name[4] = {"CAPS", "NUM", "SCR", "WRD"};
    kso_draw_text_centered(c, 32, 74, "LOCKS", true);
    for (int i = 0; i < 4; i++) {
        int x = 1 + i * 16;
        if (s->locks & lock_bit[i]) kso_fill_rect(c, x + 4, 83, 7, 5, true);
        else kso_rect(c, x + 4, 83, 7, 5, true);
        db_micro_text(c, x + (15 - db_micro_width(lock_name[i])) / 2,
                     90, lock_name[i], true);
    }

    /* Mod bar: four chips, filled with inverse caption while held. A chip
     * that becomes held fades in through Bayer dither over 200 ms, staggered
     * 100 ms per chip, so the row ripples instead of popping. */
    static const uint8_t mod_bit[4] = {
        KSO_MOD_CTRL, KSO_MOD_SHIFT, KSO_MOD_ALT, KSO_MOD_GUI
    };
    static const char *const mod_name[4] = {"CTL", "SFT", "ALT", "GUI"};
    if (s->mods != db_prev_mods) {
        db_prev_mods = s->mods;
        db_mods_ms = s->now_ms;
    }
    uint32_t mod_age = s->now_ms - db_mods_ms;
    kso_draw_text_centered(c, 32, 97, "MODS", true);
    for (int i = 0; i < 4; i++) {
        int x = 1 + i * 16;
        bool held = (s->mods & mod_bit[i]) != 0;
        int op = 16;
        if (held && mod_age < (uint32_t)i * 100u + 200u) {
            uint32_t local = mod_age > (uint32_t)i * 100u
                           ? mod_age - (uint32_t)i * 100u : 0u;
            op = (int)(local * 16u / 200u);
        }
        kso_round_rect(c, x, 106, 15, 12, 3, true);
        if (held && op > 0) {
            for (int j = 1; j < 11; j++) {
                for (int k = 1; k < 14; k++) {
                    if (dither_on(x + k, 106 + j, op)) kso_px(c, x + k, 106 + j, true);
                }
            }
        }
        db_micro_text(c, x + (15 - db_micro_width(mod_name[i])) / 2,
                     109, mod_name[i], !held || op < 16);
    }
}

static void render_right(kso_canvas_t *c, const kso_state_t *s) {
    uint32_t since = db_since(s);
    uint32_t total = s->left_presses + s->right_presses;

    kso_draw_text_centered(c, 32, 2, "ODO", true);

    /* Odometer: six boxed cards (999999 max, wraps like a real one). */
    char digs[6];
    uint32_t v = total % 1000000u;
    for (int j = 5; j >= 0; j--) {
        digs[j] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    }
    for (int i = 0; i < 6; i++) {
        int x = 2 + i * 10;
        kso_rect(c, x, 15, 9, 18, true);
        if (i == 5 && total != 0u && since < DB_ROLL_MS) {
            /* Ones card rolls: old digit exits the top, new enters below.
             * Ease-out over 800 ms: fast start, gentle settle into place. */
            int shift = ease_out((int)(since * 256u / DB_ROLL_MS)) * 16 / 256;
            char old = (char)('0' + (int)((total - 1u) % 10u));
            db_digit_win(c, old, x + 2, 20 - shift, x + 1, x + 7, 16, 31);
            db_digit_win(c, digs[i], x + 2, 35 - shift, x + 1, x + 7, 16, 31);
        } else {
            db_digit_win(c, digs[i], x + 2, 20, x + 1, x + 7, 16, 31);
        }
    }

    /* L/R split: share of all presses each half has typed. */
    kso_draw_text(c, 2, 37, "L", true);
    kso_rect(c, 10, 37, 46, 7, true);
    kso_draw_text(c, 2, 47, "R", true);
    kso_rect(c, 10, 47, 46, 7, true);
    if (total != 0u) {
        uint64_t tot = (uint64_t)total;
        kso_fill_rect(c, 11, 38, (int)(44ull * s->left_presses / tot), 5, true);
        kso_fill_rect(c, 11, 48, (int)(44ull * s->right_presses / tot), 5, true);
    }

    /* Layer dial: 8 marks on a rail; pointer caret kicks and settles. */
    int mark = (int)(s->layer & 7u);
    for (int i = 0; i < 8; i++)
        kso_vline(c, 7 + i * 7, i == mark ? 63 : 65, i == mark ? 6 : 4, true);
    kso_hline(c, 3, 69, 58, true);
    int cx = 7 + mark * 7 + db_kick(since) / 4;
    kso_hline(c, cx - 2, 57, 5, true);
    kso_hline(c, cx - 1, 59, 3, true);
    kso_hline(c, cx, 61, 1, true);

    const char *lname = s->layer_name[0] ? s->layer_name : "BASE";
    kso_draw_marquee_centered(c, 2, 60, 73, lname, s->now_ms, true);

    /* Last-key echo: inverse flash for 100 ms, then a Bayer-dithered ghost
     * fade over the next 200 ms (follow-through) before the plain outline. */
    kso_draw_text_centered(c, 32, 84, "LAST KEY", true);
    const char *key = s->last_key[0] ? s->last_key : "-";
    if (since < 100u) {
        kso_fill_round_rect(c, 2, 94, 60, 18, 3, true);
        kso_draw_text_centered(c, 32, 99, key, false);
    } else {
        kso_round_rect(c, 2, 94, 60, 18, 3, true);
        kso_draw_text_centered(c, 32, 99, key, true);
        if (since < 300u) {
            int op = (int)((300u - since) * 16u / 200u);
            for (int i = 0; i < 60; i++) {
                if (dither_on(2 + i, 94, op)) kso_px(c, 2 + i, 94, true);
                if (dither_on(2 + i, 111, op)) kso_px(c, 2 + i, 111, true);
            }
        }
    }
}

void kso_preset_render(kso_canvas_t *c, const kso_state_t *s) {
    kso_clear(c);
    if (s->is_left) render_left(c, s);
    else render_right(c, s);
}
