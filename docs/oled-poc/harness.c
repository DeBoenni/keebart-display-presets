/* Headless harness: feeds a simulated kso_state_t into a preset and dumps frames as PNG-ready PBM. */
#include "oled_preset.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void kso_preset_render(kso_canvas_t *canvas, const kso_state_t *state);

static void write_pbm(const char *path, const kso_canvas_t *c) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror("fopen"); exit(1); }
    fprintf(f, "P4\n%u %u\n", KSO_WIDTH, KSO_HEIGHT);
    /* fb is SSD1312 page layout: byte = (y/8)*64 + x, bit = y%8. Unpack to
       row-major PBM (1 = black). Lit pixel -> white (bit 0) on black bg. */
    for (unsigned y = 0; y < KSO_HEIGHT; y++) {
        uint8_t row = 0;
        for (unsigned x = 0; x < KSO_WIDTH; x++) {
            uint8_t bit = (c->fb[(y >> 3) * KSO_WIDTH + x] >> (y & 7u)) & 1u;
            row |= (uint8_t)((1u - bit) << (7u - (x & 7u)));
            if ((x & 7u) == 7u || x == KSO_WIDTH - 1u) {
                fputc(row, f);
                row = 0;
            }
        }
    }
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 6) {
        fprintf(stderr, "usage: %s out.pbm left(0/1) now_ms wpm layer last_press_ms [last_key] [layer_name] [mods] [locks] presses\n", argv[0]);
        return 2;
    }
    kso_canvas_t canvas;
    kso_state_t s;
    memset(&s, 0, sizeof(s));
    s.is_left = atoi(argv[2]) != 0;
    s.now_ms = (uint32_t)strtoul(argv[3], NULL, 10);
    s.wpm = (uint8_t)atoi(argv[4]);
    s.layer = (uint8_t)atoi(argv[5]);
    s.last_press_ms = (uint32_t)strtoul(argv[6], NULL, 10);
    const char *key = argc > 7 ? argv[7] : "";
    const char *lname = argc > 8 ? argv[8] : "BASE";
    s.mods = (uint8_t)(argc > 9 ? atoi(argv[9]) : 0);
    s.locks = (uint8_t)(argc > 10 ? atoi(argv[10]) : 0);
    s.left_presses = (uint32_t)(argc > 11 ? strtoul(argv[11], NULL, 10) : 10);
    s.right_presses = (uint32_t)(argc > 12 ? strtoul(argv[12], NULL, 10) : 8);
    strncpy(s.last_key, key, sizeof(s.last_key) - 1);
    strncpy(s.layer_name, lname, sizeof(s.layer_name) - 1);
    kso_preset_render(&canvas, &s);
    write_pbm(argv[1], &canvas);
    return 0;
}
