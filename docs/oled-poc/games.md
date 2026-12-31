# Mini-games & kinetic motion on the 64x128 OLED — idea catalog

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Scope: autonomous ("attract mode") animations and self-playing mini-games for the
Sofle Choc Pro OLED halves. Everything must be **deterministic from
`state->now_ms`** (fixed seed / derived positions, no unbounded state), C11,
integer-only, <= 2 KiB static writable data, <= 1 KiB stack per render path.

Two determinism patterns are used by the implemented PoCs and recommended for
the rest:

- **Closed form from `now_ms`** — position = f(now_ms) (triangle waves, sine
  tables, `kso_sin32`). Zero state, zero simulation. Used by `poc_dvd.c`.
- **Bounded re-simulation** — game state at time t = re-simulate `min(t, CAP)`
  ticks from a hash seed derived from the game index. Compute and stack are
  bounded by `CAP`, no persistent state. Used by `poc_snake.c`.

Sources below were found by searching what the QMK/keyboard-OLED and demoscene
communities actually ship.

---

## 1. Snake demo AI — **IMPLEMENTED** as `poc_snake.c`

- **One-liner:** a greedy self-playing snake hunts food on an 8x13 cell grid; score and length shown; restarts with a new seed if it traps itself.
- **Inspiration/source:** CampgroundLabs/qmk_userspace ships a bounded grid Snake game for Sofle OLED keyboards (`SOFLE_OLED_GAMES`, 128x64) — https://github.com/CampgroundLabs/qmk_userspace ; Tetris-on-QMK precedent: https://github.com/fofinho666/qmk_tetris ; QMK OLED driver docs: https://docs.qmk.fm/features/oled_driver .
- **Feasibility:** high. 8x13 cells of 8 px fill the 64x128 half with header/footer; render cost is one bounded simulation (<= 320 ticks, each <= 4 flood fills of <= 104 cells) — measured max stack ~928 B, zero static writable data.
- **State fields:** `now_ms` (tick clock + game seed), `wpm` (right-half footer readout).
- **Integer-only sketch:** `step = (now_ms/TICK) % GAME_TICKS`, `game = (now_ms/TICK)/GAME_TICKS`, `seed = hash32(game ^ salt)`; per tick the AI picks the safe direction minimizing Manhattan distance to food among moves whose flood-fill region still reaches the tail (tail cell free unless growing); food cell = `hash32(seed ^ eats*K) % grid`, retried up to 16 times to avoid the body; on no safe move the life restarts with `seed ^ life*0x9e3779b9`.
- **Animation mode:** `always` — the game only makes sense at ~10 fps; motion is 170 ms/tick (left) and 100 ms/tick (right).
- **Implemented:** yes — `poc_snake.c` (left = AUTO + score + length, right = FAST + WPM).

## 2. DVD logo screensaver with corner counter — **IMPLEMENTED** as `poc_dvd.c`

- **One-liner:** the classic bouncing DVD logo, inverting on every wall hit, with a corner-hit counter (the meme).
- **Inspiration/source:** r/arduino "DVD Screensaver on 128x64 OLED hits corner" — https://www.reddit.com/r/arduino/comments/t6j959/ ; history/corner-hit meme (The Office, 2007): https://en.wikipedia.org/wiki/DVD_screensaver ; corner-counting simulators: https://www.whitescreen.online/dvd-screensaver/ , https://dvdscreen.com/ .
- **Feasibility:** high. Logo box 21x12 px ("DVD" in the 5x7 font + border) inside a 60x114 px arena.
- **State fields:** `now_ms` (position, style, counters), `wpm` (right-half footer).
- **Integer-only sketch:** per axis a triangle wave in milli-pixels, `pos = tri(t*v, span*1000)` with velocities chosen so bounces land on whole ms (left: x every 1300 ms, y every 1700 ms); the pattern repeats every super period `SP = lcm(2*iv_x, 2*iv_y)`, so `t` is taken `mod SP` (no overflow: `t*v <= 2.7e6`); corner hits happen exactly at multiples of `lcm(iv_x, iv_y)`, so `corners = now / lcm(...)` — closed form, no loop; wall-hit count `now/iv_x + now/iv_y` flips the logo between outline and inverted (its parity is even per super period, so it stays consistent).
- **Animation mode:** `always` — continuous bounce at 10 fps; 1x speed left, 2x speed with ghost trail + bounce/WPM counters right.
- **Implemented:** yes — `poc_dvd.c`. Verified: corner hit at now=22100 ms (left) and 14950 ms (right) lands the logo exactly in the bottom-right corner and increments `C`.

## 3. Pong vs simple AI (attract mode)

- **One-liner:** a ball rallies against a CPU paddle that tracks it with capped speed; score ticks on misses.
- **Inspiration/source:** attract-mode self-playing demos are standard in arcade recreations (mdavy-cmd/asteroids adds attract mode — https://github.com/mdavy-cmd/asteroids ); Space Invaders on Arduino OLED: https://github.com/Ahmadalhomsi/Space-Invaders-Arduino-Proteus , Hackaday ATtiny85 version: https://hackaday.io/project/183483-space-invaders-on-the-arduino ; raw-framebuffer QMK animations: https://github.com/Ocelot08/QMKanim .
- **Feasibility:** high. 64x128 is roomy; ball 3x3, paddles 2x12 px. Use bounded re-simulation (<= 600 frames) or closed-form reflection: reflect ball velocity on wall/paddle hits, paddle y = clamp(ball_y + offset, capped step per frame).
- **State fields:** `now_ms`; optionally `last_press_ms` to serve on keypress.
- **Integer-only sketch:** fixed-point ball pos `x += vx` per 30 ms tick with `vx = ±3..6` px/frame; paddle AI: `py += clamp(ball_y - py, -2, 2)`; miss when `x < 0` or `x > 63` → score++, re-serve from center with hashed angle.
- **Animation mode:** `always` (10 fps rally).
- **Implemented:** no — follow-up candidate.

## 4. Orbiting satellites around a planet

- **One-liner:** a ringed planet with 2-3 moons on elliptical integer orbits, occluded when behind the planet.
- **Inspiration/source:** demoscene orbit/planet routines — http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code ; SSD1306 starfield demo: https://github.com/plrang/starfield_esp8266_demo .
- **Feasibility:** high. Planet = `kso_fill_circle` r=14 + ring via two ellipse passes; moons are single px (or 2x2) at `cx + r*kso_sin32(phase)/127`, `cy + r2*kso_sin32(phase+8)/127` with per-moon periods; draw far-side moons first, planet, then near-side moons (painter's algorithm via sin sign).
- **State fields:** `now_ms` only.
- **Integer-only sketch:** `phase_i = now_ms/PERIOD_i + i*11`, radius fixed per moon, `x = cx + R*kso_sin32(ph)/127`, `y = cy + R2*kso_sin32(ph+8)/127`; behind = `kso_sin32(ph+8) < 0`.
- **Animation mode:** `always`.
- **Implemented:** no.

## 5. Falling tetris-like blocks that stack

- **One-liner:** tetrominoes fall, rotate and lock into a stack; full rows flash and clear.
- **Inspiration/source:** qmk_tetris on 128x32 OLED — https://github.com/fofinho666/qmk_tetris ; Arduino Tetris with OLED: https://github.com/Skala-Taras/Arduino-Tetris , https://projecthub.arduino.cc/BADFEED/tetris-clone-with-oled-ssd1306-i2c-for-arduino-nano-uno-ef8a8a .
- **Feasibility:** medium-high. Same bounded re-simulation as snake: playfield 8x13 cells, active piece from `hash32(piece_idx)` (7 tetrominoes x 4 rotations precomputed as bitmasks), gravity tick 200 ms, lock on contact, row clear when all 8 cells filled. Cap sim at ~400 ticks.
- **State fields:** `now_ms`; `wpm` can speed the drop interval.
- **Integer-only sketch:** piece cells as 4 (x,y) offsets from a const table; collision = occupancy bitmask (u128 not needed — 8x13 as 13 uint8_t rows); line clear shifts rows down.
- **Animation mode:** `always`.
- **Implemented:** no — follow-up candidate (shares the snake re-sim harness).

## 6. Multi-shape bouncing with collision counters

- **One-liner:** ball + square + triangle each bounce on their own periods (extends `poc_bounce.c`); simultaneous bounces counted.
- **Inspiration/source:** the original "bouncing ball"/DVD screensaver lineage: https://en.wikipedia.org/wiki/DVD_screensaver ; demoscene bouncing-logo effects: http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code .
- **Feasibility:** high — pure closed form like `poc_dvd.c`; shapes drawn with `kso_fill_circle`/rect/line.
- **State fields:** `now_ms`, `wpm` (scales speeds, as in `poc_bounce.c`).
- **Integer-only sketch:** each shape i has `(vx_i, vy_i, span)`; `pos = tri(t*v, span)`; "collision" counter = times two axes of two shapes bounce within the same 100 ms window — approximated by counting coincidences inside one super period (bounded loop over the lcm).
- **Animation mode:** `always`.
- **Implemented:** no (`poc_bounce.c` covers a single ball + equalizer; this adds multi-shape + counters).

## 7. Starfield warp

- **One-liner:** stars streak outward from the center with perspective growth.
- **Inspiration/source:** SSD1306 starfield demo: https://github.com/plrang/starfield_esp8266_demo ; sizecoding starfield pseudocode (the `x = 127*x/z + cx` projection) — http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code ; full-screen OLED animations in the wild: r/olkb "Ocean Dream" https://www.reddit.com/r/olkb/comments/mktnzq/ .
- **Feasibility:** high. 24 stars, each with hashed (x, y, z); per frame `z = (z0 - speed*t) mod 128 + 1`; plot `px = 32 + x*64/z`, `py = 64 + y*32/z`; size 1-2 px by z. All integer division.
- **State fields:** `now_ms`.
- **Animation mode:** `always`.
- **Implemented:** no.

## 8. Matrix digital rain

- **One-liner:** columns of falling katakana-ish glyphs with bright heads; keypresses spawn bursts.
- **Inspiration/source:** matrix rain on a Corne OLED keymap: https://github.com/daniel4875/qmk-crkbd-keymap ; QMK animation collections: https://github.com/marekpiechut/qmk-animations , https://github.com/filterpaper/qmk_oled_animations .
- **Feasibility:** high. 16 columns x 4 px; head y = `(t*speed_col + seed_col) mod 128`, speed from hash; trail = dimmer pixels (single px at hashed rows below head); glyph = 3x5 blob from hash.
- **State fields:** `now_ms`, `last_press_ms` (burst on typing), `wpm` (rain speed).
- **Animation mode:** `balanced` — pretty when idle, cheap at 2 fps.
- **Implemented:** no (another agent's `poc_rain`-style file may exist; this entry is the catalog record).

## 9. Conway's Game of Life

- **One-liner:** a seeded soup evolves on the whole 64x128 half (2x2 px cells = 32x64 grid).
- **Inspiration/source:** CGOL on SSD1306: https://github.com/weightan/cgol_i2c_oled_arduino ; CGOL on a QMK 128x64 OLED (video): https://www.youtube.com/watch?v=1h1coIJXcSQ ; cellular automata on OLED: https://www.hackster.io/runtimeprojects/arduino-and-oled-based-cellular-automata-c09192 .
- **Feasibility:** medium. 32x64 = 2048 cells; use bounded re-simulation: `gen = (now/GEN_MS) % 128`, re-simulate up to 128 generations from a hash-seeded soup; two 256-byte row buffers (one row of 32 cells... actually two full grids of 2048 bits = 512 B total as bitmaps) — fits stack if grids are 2 x 256 B bit-packed arrays.
- **State fields:** `now_ms`.
- **Integer-only sketch:** next cell = `(n == 3) || (alive && n == 2)` with neighbor count from bit-packed rows (shifts + masks, no per-bit loop over all cells is fine: 2048 cells x 8 neighbor reads = 16k ops/gen x 128 gens = 2M ops worst — acceptable at 10 fps only if CAP lowered to ~32 gens; otherwise use `balanced`).
- **Animation mode:** `balanced` (2 fps idle is fine for GoL; 10 fps while typing).
- **Implemented:** no.

## 10. Integer plasma

- **One-liner:** classic sine plasma as a 1-bit dithered blob field.
- **Inspiration/source:** sizecoding plasma pseudocode — http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code ; demo effects catalog: https://seancode.com/demofx/ .
- **Feasibility:** medium. 64x128 = 8192 px/frame; `v = kso_sin32(x*2+t) + kso_sin32(y*3-t) + kso_sin32((x+y)+t*2)` (~25k table lookups/frame, fine on RP2040 at 10 fps); light pixel when `v > threshold`, with a 2x2 Bayer-style dither using `(x^y)&3` to fake grayscale.
- **State fields:** `now_ms`; `wpm` can warp the time step.
- **Animation mode:** `always`.
- **Implemented:** no.

## 11. Lissajous oscilloscope

- **One-liner:** a scope trace cycling through Lissajous figures (a:b frequency ratios) with a fading trail.
- **Inspiration/source:** sizecoding param curves; classic scope XY demos in the demoscene — http://www.sizecoding.org/wiki/Design_Tips_and_Demoscene_effects_with_pseudo_code .
- **Feasibility:** high. `x = 32 + 30*kso_sin32(a*t/P)/127`, `y = 64 + 56*kso_sin32(b*t/P + ph)/127` for ratio pairs (3:2, 5:4, 1:1...) cycling every few seconds; draw current point plus the last 24 points (bounded trail from `t - k*step`).
- **State fields:** `now_ms`.
- **Animation mode:** `always`.
- **Implemented:** no.

## 12. Typing pet (bongo cat) — reactive companion, not autonomous

- **One-liner:** a cat sprite whose paws hit on each keypress, idle pose otherwise.
- **Inspiration/source:** QMK OLED bongo cat: https://github.com/nwii/oledbongocat , https://github.com/CountKeepo/Bongocat-animation-in-QMK-and-VIAL , input-tracking revision https://github.com/pedker/OLED-BongoCat-Revision ; 128x32 fit: https://www.reddit.com/r/MechanicalKeyboards/comments/nsmx2j/ .
- **Feasibility:** high on 64x128 (room for a 24x16 sprite x 2 poses + WPM). Not autonomous by nature — included as the reactive counterpoint to the attract-mode ideas.
- **State fields:** `last_press_ms`, `left_presses`, `right_presses`, `wpm`.
- **Animation mode:** `events` or `balanced` — redraw on keypress; pose decays with `now_ms - last_press_ms`.
- **Implemented:** no (out of scope for the autonomous-games wave; another agent's `poc_bongocat.c` exists in this folder).

## 13. Breakout / space-invaders attract mode

- **One-liner:** a paddle breaks a brick wall, or invaders descend and shoot back, fully self-playing.
- **Inspiration/source:** Hackaday Space Invaders on ATtiny85 + OLED: https://hackaday.io/project/183483-space-invaders-on-the-arduino ; attract mode in arcade recreations: https://github.com/mdavy-cmd/asteroids ; QMK animation repos: https://github.com/marekpiechut/qmk-animations .
- **Feasibility:** medium. Same bounded re-simulation pattern as snake: invaders 5x3 px in a 6x3 grid marching side to side (direction flip at edge), bombs from hashed columns, paddle AI tracks the lowest bomb; brick wall = occupancy rows; cap ~500 ticks.
- **State fields:** `now_ms`; `wpm` can raise difficulty.
- **Animation mode:** `always`.
- **Implemented:** no — follow-up candidate (another agent's `poc_invaders.c` exists; this catalog entry records the design).

---

## Implementation notes for the next wave

- Prefer **closed form from `now_ms`** when the motion is periodic (DVD, orbits, Lissajous, starfield): take `t mod lcm(periods)` first so no `uint32_t` multiply can overflow.
- Prefer **bounded re-simulation** for games with irreversible state (snake, tetris, pong, invaders): `step = (now/TICK) % CAP`, seed from `(now/TICK)/CAP`; keep per-frame compute under ~500k simple ops and stack under 1 KiB (snake measures 760 B for `render_half`, ~928 B worst path).
- Both halves must be meaningful: split as scene/telemetry (e.g. snake left = AUTO + score/length, right = FAST + WPM) or mirrored variants at different speeds.
- Animation mode: `always` for continuous kinetic motion; `balanced` for slow-evolving scenes (GoL, rain) where 2 fps idle is fine.
