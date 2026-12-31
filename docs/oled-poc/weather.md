# Weather & ambient particle animations — idea catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Scope: 64x128 1-bit SSD1312 OLED halves (Sofle Choc Pro), `kso_canvas_t` page-layout
framebuffer, integer-only C11, no heap/sleeps/device access, <= 2 KiB static writable
data, <= 1 KiB stack per render path, first line of each poc is the animation mode
(`events` / `balanced` / `always`). All scenes below are **stateless**: position is
derived from `state->now_ms` (plus `wpm` for intensity), so previews are reproducible
and the renderer keeps no hidden state between frames.

## Implemented in this wave

| File | Mode | Left half | Right half |
| --- | --- | --- | --- |
| `poc_rain.c` | `balanced` | Rain shower: cloud, streaks, ground splashes, "RAIN" label, occasional double-strobe full-screen lightning flash | Matrix-style digital rain: 8 glyph columns, bright heads + dim trails, "MATRIX" chip |
| `poc_storm.c` | `balanced` | Lightning storm: cloud, heavy rain, procedural jagged bolt (iterative midpoint displacement + branch); strobe = white flash with bolt knocked out black, then afterglow bolt | Drizzle on glass: sliding 2x2 droplets with bead trails + twinkling pinned droplets inside a window frame with mullions |

Verified headless with `harness.c`: both compile clean under
`gcc/clang -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk`, frames rendered to PBM
at typing/idle/flash/afterglow timestamps and inspected as ASCII; repeated renders are
byte-identical (deterministic); stack max 128 B, static data <= 128 B per file.

## Sources surveyed (QMK / OLED / demoscene communities)

- QMK OLED driver docs — https://docs.qmk.fm/features/oled_driver
- Matrix digital rain on a split keyboard right OLED (status on left):
  daniel4875/qmk-crkbd-keymap — https://github.com/daniel4875/qmk-crkbd-keymap
- QMK OLED animation collections (incl. WPM-reactive): marekpiechut/qmk-animations
  https://github.com/marekpiechut/qmk-animations · mattsn0w/qmk-animations
  https://github.com/mattsn0w/qmk-animations · Ocelot08/QMKanim
  https://github.com/Ocelot08/QMKanim · hexcowboy/superloop https://github.com/hexcowboy/superloop
- WPM-responsive OLED animation example: QMK PR #9264
  https://github.com/qmk/qmk_firmware/pull/9264/files
- Full-screen vertical OLED scene that reacts to typing: "Ocean Dream", r/olkb
  https://www.reddit.com/r/olkb/comments/mktnzq/
- Demoscene effect pseudocode (starfield projection, tunnels, plasma): SizeCoding wiki
  http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code ·
  rfdslabs/demoscene https://github.com/rfdslabs/demoscene · insolitdust plasma
  https://insolitdust.sourceforge.net/code.html · U8G2 SSD1306 graphics demos
  https://github.com/OkuboHeavyIndustries/U8G2_SSD1306_graphics_demos
- Procedural lightning via midpoint displacement: Craft of Coding
  https://craftofcoding.wordpress.com/2021/09/13/recursive-patterns-lightning-bolts/ ·
  canvas snippet https://webdevpuneet.com/ui-snippets/canvas-procedural-lightning/ ·
  bevy_procedural_lightning https://github.com/greysquirr3l/bevy_procedural_lightning
- Fireflies (wandering particles, per-agent blink rhythm): particles.alexandrudan.com
  https://particles.alexandrudan.com/ · tileio fireflies layer https://tileio.com/layer/fireflies ·
  drunkard's-walk reference: RogueBasin https://www.roguebasin.com/index.php/Random_Walk_Cave_Generation
- Rain on glass (stick-slip droplets, trails, cellular-automata models): jeantimex/raindrop
  https://github.com/jeantimex/raindrop · Emergent Mind rainy-window
  https://www.emergentmind.com/visualizations/rainy-window · heuristic droplet paper
  https://www.researchgate.net/publication/259096535
- 2D drifting clouds / parallax: iquilezles dynamic clouds https://iquilezles.org/articles/dynclouds/ ·
  pixel-art parallax clouds https://www.pixel-editor.com/articles/cloudy-night-sky-animation
- 4x4 Bayer ordered dithering for 1-bit gradients on SSD1306: 1-Bit Doom on ESP32 OLED
  https://www.sanderdesnaijer.com/projects/1-bit-doom · ditherpunk
  https://chaosgoo.com/en/ditherpunk-the-art-of-dithering/ · OLED pixel studio
  https://blinknbuild.in/tools/oled-pixel-studio/image-to-pixel
- Weather "theater" bundle (clouds, lightning, rain on glass, fireflies) as one scene set:
  Bachias/desktop-weather-widget PR #3 https://github.com/Bachias/desktop-weather-widget/pull/3

## Idea catalog

### 1. Rain shower with occasional lightning flash — IMPLEMENTED (`poc_rain.c`, left)
- One-liner: cloud + slanted rain streaks + ground splashes; ~1 slot in 6 of 1.6 s gets a double-strobe full-screen flash.
- Source: QMK keymaps pair status with ambient scenes (daniel4875/qmk-crkbd-keymap); flash = sheet lightning as full-frame invert, the classic 1-bit trick.
- Feasibility: high — 22 streaks cost 22 short `kso_line` calls; flash is one `kso_fill_rect`.
- State fields: `now_ms` (drop phase, flash schedule), `wpm` (fall speed `wpm/40`, wind slant `wpm/24`).
- Math sketch: `tick = (now_ms/26) % 8192; ph = (tick*v + seed*61) % span; y = y0+ph`; splash when `ph >= span-4`; flash slot `s = now_ms/1600`, strobe iff `(hash32(s^K)&7)==3 && (t<70 || 120<=t<200)`.
- Mode: `balanced` — ambient scene should run at ~10 fps while typing and throttle to 2 fps idle (like `poc_snow.c`); flashes still land at 2 fps.
- Implemented: yes, `poc_rain.c` left half.

### 2. Matrix-style digital rain — IMPLEMENTED (`poc_rain.c`, right)
- One-liner: 8 columns of falling 5x7 glyphs, bright head char from `"@%#*M0WX"`, dim trail chars from `".:'|"`.
- Source: daniel4875/qmk-crkbd-keymap renders matrix rain on the right OLED; marekpiechut/mattsn0w animation packs; sibling `poc_matrix.c` in this folder explores the same effect.
- Feasibility: high — 8 columns x (1 head + 5 trail) glyph draws; cell grid = 16 rows of 8 px fits 128 px exactly.
- State fields: `now_ms` (head cell position), `wpm` (per-column step `70 + seed*18 - wpm/6`, clamped >= 38 ms).
- Math sketch: `n = (now_ms/step) % (ROWS+TRAIL+2); cell = n + seed%3 - TRAIL;` draw head at `cell*8` if in range, trail glyphs at `cell-t`.
- Mode: `balanced` — glyph stepping at ~90-140 ms/cell is already slow; 10 fps active is plenty, idle throttle saves power.
- Implemented: yes, `poc_rain.c` right half.

### 3. Lightning storm with procedural bolt — IMPLEMENTED (`poc_storm.c`, left)
- One-liner: on ~1 slot in 7 of 1.4 s, a jagged bolt (iterative midpoint displacement, depth 4 -> 17 points + 1 branch) flashes as a white screen with the bolt knocked out black (double strobe), then glows faintly for ~180 ms.
- Source: midpoint-displacement lightning (craftofcoding, webdevpuneet, bevy_procedural_lightning); sheet-lightning full-frame flash as used in OLED demos.
- Feasibility: high — iterative (non-recursive) displacement, no heap; bolt arrays are 128 B static.
- State fields: `now_ms` (flash slot, bolt seed, rain speed), `wpm` (rain speed/slant).
- Math sketch: `fseed = hash32(slot ^ K)`; `x0 = 24 + fseed%17`, `x1 = x0 + (fseed>>5)%13 - 6`; per level `disp = 16>>level`, midpoint `m += hash%（2*disp+1) - disp`; draw `kso_line` between consecutive points, twice (+1 px) when thick.
- Mode: `balanced` — flashes are rare and short; 2 fps idle still shows them (a 70 ms strobe at 2 fps may be missed occasionally, acceptable for ambient).
- Implemented: yes, `poc_storm.c` left half.

### 4. Drizzle on glass (window pane) — IMPLEMENTED (`poc_storm.c`, right)
- One-liner: droplets slide down a window frame with mullions, leaving 1-4 bead trails; pinned droplets twinkle.
- Source: jeantimex/raindrop and Emergent Mind rainy-window (stick-slip + trails); simplified to deterministic sliding drops; Bachias weather-widget PR lists "rain on the glass" as a theme.
- Feasibility: high — 14 sliding + 6 pinned droplets, all stateless; frame is 3 lines + 1 rect.
- State fields: `now_ms` (slide position, wobble phase, twinkle), `wpm` (step `110 + seed*40 - wpm/8`, clamp >= 70).
- Math sketch: `t = (now_ms/step) % 95; y = 14+t; x = base + (kso_sin32(now_ms/260 + i*7)*2)/127;` head 2x2 px, trail beads at `y-3-k*3`.
- Mode: `balanced` — slow drizzle; idle throttle fine.
- Implemented: yes, `poc_storm.c` right half.

### 5. Fireflies at night — NOT implemented (follow-up candidate)
- One-liner: ~10 fireflies wander on Lissajous paths and blink on individual phases over a dark field with a horizon line.
- Source: particles.alexandrudan.com (wandering pulsing particles) and tileio.com/layer/fireflies (random walk + own blink rhythm); sibling `poc_fireflies.c` exists in this folder.
- Feasibility: high — per fly: `x = cx + A*sin32(a*t+phi)/127`, `y = cy + B*sin32(b*t)/127`, blink `on = sin32(t*speed + i*7) > threshold`; 2x2 px when lit.
- State fields: `now_ms` only; optionally `wpm` scales blink rate (excited fireflies when typing).
- Mode: `balanced` — gentle ambient motion; 2 fps idle still twinkles.
- Implemented: no (sibling `poc_fireflies.c` covers a variant; a weather-doc version would tie blink to `last_press_ms`).

### 6. Drifting clouds (parallax) — NOT implemented (follow-up candidate)
- One-liner: 2-3 parallax cloud layers (overlapping circle blobs) scrolling at different speeds across the top of the screen.
- Source: iquilezles dynamic 2D clouds; pixel-editor parallax clouds guide; Bachias weather widget cloud layer.
- Feasibility: medium-high — integer blob clouds (precomputed sprite rows blitted with `kso_blit_mask` at wrapped x offsets) are cheaper than per-pixel noise on 64 px wide.
- State fields: `now_ms` (scroll offsets), `wpm` (wind speed = scroll rate).
- Math sketch: `xoff = (now_ms * (1 + wpm/30) / 200) % (64 + CLOUD_W)`; draw blob at `xoff - CLOUD_W` and `xoff` for wrap.
- Mode: `balanced` — slow drift; idle can drop to 2 fps.
- Implemented: no.

### 7. Starfield + meteor shower — NOT implemented
- One-liner: classic demoscene starfield (points projected from a moving z) plus occasional diagonal meteors with fading trails.
- Source: SizeCoding wiki starfield pseudocode (`px = cx + x*128/z`); rfdslabs/demoscene; sibling `poc_starfield.c` in this folder.
- Feasibility: high — 20 stars, integer-only projection; meteor = short line with per-pixel twinkle.
- State fields: `now_ms`; `wpm` could set star speed (typing = warp).
- Mode: `always` or `balanced`; balanced preferred for power.
- Implemented: no.

### 8. Integer plasma background — NOT implemented
- One-liner: classic plasma `v = sin32(x*a+t) + sin32(y*b+t) + sin32((x+y)*c+t)`, thresholded to 1-bit with a 4x4 Bayer matrix for dithered "gray".
- Source: insolitdust plasma tutorial; rfdslabs/demoscene; Bayer 4x4 dithering on SSD1306 (1-Bit Doom ESP32, ditherpunk).
- Feasibility: medium — full-screen plasma is 8192 `kso_sin32` calls/frame, heavy for RP2040 at 10 fps; restrict to a band or use it behind status text (like `poc_status.c` layout).
- State fields: `now_ms` (phase), `wpm` (plasma speed).
- Mode: `balanced` (10 fps active) — plasma wants continuous redraw, idle throttle acceptable.
- Implemented: no.

### 9. Puddle ripples on the ground line — NOT implemented
- One-liner: when a rain streak hits the ground line, an expanding 1-2 px ring ripples outward on the line (deterministic from drop phase).
- Source: rain-on-glass / rainy-window sims (jeantimex/raindrop) where impacts spawn waves; classic effect paired with rain scenes.
- Feasibility: high — reuse the rain drop phase: when `ph` wraps (drop "lands"), ring radius = time since wrap, draw 2-3 px on the ground line at the drop's x.
- State fields: `now_ms`, `wpm`.
- Mode: `balanced`.
- Implemented: no (foldable into `poc_rain.c` left as a small patch).

### 10. Fog / mist band — NOT implemented
- One-liner: a horizontal drifting band where 4x4 Bayer thresholds create a dithered fog density that scrolls slowly.
- Source: Bayer ordered dithering (ditherpunk, 1-Bit Doom on ESP32 OLED); fog/mist layers in demoscene intros.
- Feasibility: medium — 64x16 band of dithered pixels is cheap; scrolling via phase offset in the threshold lookup.
- State fields: `now_ms`; `last_press_ms` could thicken fog when idle.
- Mode: `balanced`.
- Implemented: no.

### 11. Day/night cycle with dithered sun/moon — NOT implemented
- One-liner: a sun/moon disc arcs across the sky on a slow cycle; sky "gradient" rendered with Bayer dither bands.
- Source: 1-bit dithering gradients on SSD1306 (OLED pixel studio, ditherpunk); weather-widget day cycle (Bachias PR #3).
- Feasibility: medium — dithered sky is full-screen work; keep the disc simple (fill_circle) and dither only 2-3 bands.
- State fields: `now_ms` (cycle phase), `layer` could select day/night palette.
- Mode: `balanced` (very slow cycle; 2 fps idle plenty).
- Implemented: no.

### 12. Wintry mix (rain + snow simultaneously) — NOT implemented
- One-liner: `poc_snow.c`-style flakes plus `poc_rain.c`-style streaks in one scene, mixed by a slow time-varying ratio.
- Source: repo's own `poc_snow.c`; weather "wintry mix" as a scene; sibling PoCs show both halves already exist separately.
- Feasibility: high — sum of two proven particle loops; ratio `r = (sin32(now_ms/9000)+127)/254` picks snow vs drop per index.
- State fields: `now_ms`, `wpm`.
- Mode: `balanced`.
- Implemented: no.

### 13. Thunder screen-shake — NOT implemented
- One-liner: during a lightning strobe, offset the whole scene by 1 px in a hash-jitter direction for 2-3 frames ("the screen shakes with thunder").
- Source: demoscene shake/rumble; pairs naturally with idea 3's flash.
- Feasibility: trivial — render scene into canvas, then shift all bytes? No: cheaper to add a global `dx,dy = hash(slot)%3-1` to every draw call via the existing helpers' coordinates (or draw scene then memmove rows by 1 px using page-layout shifts).
- State fields: `now_ms` only.
- Mode: `balanced`.
- Implemented: no (small patch on top of `poc_storm.c`).

## Follow-up wave candidates (top unimplemented)

1. **Fireflies at night** (idea 5) — strong contrast scene for the right half, cheap, great with a storm left half.
2. **Drifting parallax clouds** (idea 6) — fills the sky half of any weather preset; pairs with rain/storm.
3. **Puddle ripples** (idea 9) — tiny patch on `poc_rain.c`, big realism payoff on the ground line.
4. **Thunder screen-shake** (idea 13) — tiny patch on `poc_storm.c` strobe frames.
5. **Wintry mix** (idea 12) — combines two proven scenes.
6. Starfield/meteors (7), plasma (8), fog band (10), day/night cycle (11) — heavier or more abstract; lower priority for a keyboard OLED.

## Verification recipe (headless)

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk \
    docs/oled-poc/harness.c docs/oled-poc/poc_rain.c -o /tmp/poc_rain
/tmp/poc_rain /tmp/frame.pbm 1 8200 87 2 7800 k NAV 2 1 42 31   # left, typing
/tmp/poc_rain /tmp/frame2.pbm 0 41000 0 0 60000 BASE 0 0 100 80 # right, idle
# flash frames: poc_rain at now_ms=16030/16150 (full-screen strobe),
# poc_storm at now_ms=30/150 (strobe, bolt knocked out) and 260 (afterglow bolt)
```
