# OLED display proof of concepts — Sofle Choc Pro (64x128)

Sandbox-first exploration of custom OLED display designs for a wired
**Sofle Choc Pro** with two 64x128 OLED halves. This folder documents the
findings and ships the proof-of-concept renderer code — **316 designs**,
produced by several parallel agent sessions, each design in its own file.
It is **not** a `presets/community/` submission yet — see "Next steps" below.

## Folder layout

```
docs/oled-poc/
├── README.md            ← this guide: ABI, verification, next steps
├── CATALOG.md           ← generated index of all 316 designs + conventions
├── <topic>.md           ← research catalogs per theme (weather, space, math, …)
├── designs/<family>/    ← one poc_*.c per design, 14 family dirs
├── html/<family>/       ← one rendered preview page per design
├── harness.c            ← renders one frame per process → PBM
├── sequence.c           ← renders a frame sequence in one process
├── check.sh             ← per-file verifier (strict compile + render + budgets)
├── index.py             ← regenerates the CATALOG.md index (--check = CI mode)
├── pbm_ascii.py         ← PBM → terminal ASCII, for quick eyeballing
├── render_png.py        ← PBM → PNG
├── build_html.py        ← rebuilds html/ previews
└── organize_designs.py  ← moves new flat poc_*.c files into designs/<family>/
```

`designs/` families: `status` (29), `instruments` (20), `reactive` (11),
`games` (19), `ambient` (36), `weather` (11), `seasonal` (14), `scenes` (12),
`demoscene` (44), `math` (28), `dune` (13), `star-wars` (14),
`warhammer-40k` (14), `marvel` (13), `minecraft` (38). Franchise-themed dirs
use original procedural geometry only — no sprites, logos or character designs.

## How custom OLED designs work in this repo

- One C file implements `kso_preset_render(kso_canvas_t *, const kso_state_t *)`
  (ABI in `sdk/oled_preset.h`). Drawing helpers (pixels, lines, rects,
  circles, 5x7 font, marquee text, `kso_sin32`) live in `sdk/oled_canvas.h`.
- The canvas is a 64x128 1-bit framebuffer in SSD1312 portrait page layout
  (byte = `(y/8)*64 + x`, bit = `y%8`).
- `state->is_left` selects the left/right half. Available state: `layer`,
  `layer_name[33]`, `mods` (CTRL/SHIFT/ALT/GUI bits), `locks`
  (NUM/CAPS/SCROLL/CAPS_WORD), `wpm`, `left_presses`, `right_presses`,
  `last_press_ms`, `now_ms`, `last_key[33]`.
- The first line `// Animation: events | balanced | always` selects the
  redraw cadence: events = redraw only on key/status change, balanced =
  ~10 fps active, 2 fps after 10 s idle, sleep after 60 s, always = 10 fps
  while awake. `now_ms` drives time-based animation.
- Hard limits: C11, integer-only math, no heap/sleeps/device access,
  <= 2 KiB static writable data, <= 1 KiB stack per render path.
- Build/simulator flags used by `preview.py`:
  `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic` against `sdk/`.
- Submission shape (later): `presets/community/<id>/` with `preset.json`
  (schema example: `presets/official/keebart_horizon/preset.json`,
  `boards: ["sofle_choc_pro"]` for the wired OLED Sofle), an open-source
  license, and `oled/preset.c`. Live preview: `python3 preview.py --name <id>`.
  Flash via the fork's Actions workflow "Test on my keyboard".

## Proof of concepts

`CATALOG.md` carries the generated index of **every** design (file path, mode,
name, one-line description) plus the shared conventions and the family table.
A curated sample:

| File | Mode | Content |
| --- | --- | --- |
| `designs/status/poc_status.c` | `events` | Left: layer pill + pips, CTRL/SHFT/ALT/GUI chips, last-key box, lock flags. Right: 3x-scaled WPM, total/L/R key counters, layer/key echo. Lowest power. |
| `designs/reactive/poc_bounce.c` | `always` | Left: bouncing ball with fading trail, speed scales with WPM. Right: travelling-wave equalizer bars + WPM. Stateless — position derived from `now_ms`. |
| `designs/demoscene/poc_wave.c` | `balanced` | Typing-reactive sine wave (amplitude from `wpm` + time since `last_press_ms`). Left: wave + layer pill + last key. Right: wave + 1 s-sampled WPM history bars. |
| `designs/ambient/poc_fireworks.c` | `always` | Sylvester fireworks, fully deterministic from `now_ms`. Left: starfield + two staggered launching rockets with particle bursts. Right: big central burst + scrolling marquee. |
| `designs/weather/poc_snow.c` | `balanced` | Snowfall, deterministic from `now_ms`; fall speed follows `wpm`. Left: six-arm snowflake ornament + snow. Right: denser snowfall + WPM readout. |
| `designs/status/poc_clock.c` | `balanced` | Left: analog clock face (hands from `kso_sin32`) + digital `HH:MM:SS`. Right: big `HH:MM`, seconds bar, WPM gauge, counters, locks. |
| `designs/status/poc_battery.c` | `events` | Left: battery gauge + charging bolt + link/host state. Right: uptime, keypress heat strip, mod chips, lock matrix. (Battery/USB are simulated from `now_ms` — the ABI has no such fields yet.) |
| `designs/reactive/poc_ripple.c` | `balanced` | Keypress ripple rings + impact splash + WPM-burst screen shake. Right: 6x5 mini keymap with the hot key rippling. |
| `designs/games/poc_snake.c` | `always` | Self-playing snake (greedy demo-AI), bounded re-simulation from `now_ms`. Right: faster tick + score. |
| `designs/reactive/poc_dvd.c` | `always` | DVD-logo screensaver with corner-hit counter, closed-form triangle waves. Right: 2x logo + ghost trail. |
| `designs/ambient/poc_aurora.c` | `balanced` | Bayer-dithered aurora curtains + stars + mountains. Right: crescent moon + marquee. |
| `designs/math/poc_math_lorenz.c` | `always` | Lorenz attractor re-integrated in fixed point from a fixed seed every frame. |
| `designs/demoscene/poc_plasma.c` | `always` | Sum-of-sines plasma through 4x4 Bayer dithering; right half shows contour isolines. |
| `designs/seasonal/poc_xmas.c` | `balanced` | Christmas tree with twinkling lights + gift half + snowfall. |
| `designs/scenes/poc_glitch.c` | `balanced` | Glitch deck: dithered gradient panel, scramble text, slice displacement, CRT scanlines, progress ring. |

The research catalogs behind the family groups (idea → source → feasibility →
math sketch → implemented-or-not) are the topic docs: `weather.md`, `space.md`,
`ocean.md`, `seasonal.md`, `status-telemetry.md`, `typing-reactive.md`,
`games.md`, `text-ui.md`, `math.md`, `turtle-animations.md`, `minecraft.md`.
Bare `poc_*.c` references inside them resolve under `designs/`.

## Verification (headless, no keyboard)

- `check.sh <file...>` (no argument: every `designs/*/poc_*.c`) is the one
  command that proves a design: strict compile, link against `harness.c`, both
  halves rendered for idle, typing and three later frames (+300 ms, +1.3 s,
  +4 s), then ink coverage, frame-to-frame motion, writable statics and stack
  use per file. Designs that carry their own simulation state are replayed in
  one process by `sequence.c`, because a fresh process only ever shows their
  first frame. It needs `gcc`; on this machine that is WSL Debian:

  ```sh
  MSYS_NO_PATHCONV=1 wsl -d Debian -e bash \
      /mnt/c/Users/benja/projects/keebart-display-presets/docs/oled-poc/check.sh
  ```

- `harness.c` feeds a simulated `kso_state_t` (layer/mods/locks/wpm/presses/
  `now_ms`) into a preset and dumps the framebuffer as a binary PBM.
- `render_png.py out.png frame.pbm [scale]` turns one harness frame into a PNG
  with white ink on black, for reading a layout without a keyboard;
  `pbm_ascii.py frame.pbm` prints it as terminal ASCII (`#` = lit pixel).
- `index.py` regenerates the `CATALOG.md` index; `--check` fails when stale.
- `build_html.py` rebuilds the `html/` preview pages from `designs/`.
- All 316 PoCs compile cleanly with the repo's strict flags
  (`gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk`) and stay within
  the budgets: max stack well under 1 KiB per render path, writable statics
  far below 2 KiB. (`stack_usage.py` needs `arm-none-eabi-gcc`, not available
  in the sandbox; `check.sh -fstack-usage` covers the host side.)

Reproduce locally:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk \
    docs/oled-poc/harness.c docs/oled-poc/designs/demoscene/poc_wave.c -o /tmp/poc
/tmp/poc /tmp/frame.pbm 1 8200 87 2 7800 k NAV 2 1 42 31   # left half, typing
python3 docs/oled-poc/pbm_ascii.py /tmp/frame.pbm
```

## Next steps

1. Pick a PoC from `CATALOG.md`, copy it to `presets/community/<id>/oled/preset.c`,
   add `preset.json` + LICENSE.
2. `python3 preview.py --name <id>` for live browser preview.
3. Open a design PR (or flash directly via "Test on my keyboard").
