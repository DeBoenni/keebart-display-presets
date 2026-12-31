# Text & UI patterns — idea catalog (64x128 1-bit OLED, Sofle Choc Pro)

> Where this fits: research catalog from one parallel wave of `docs/oled-poc/`.
> The folder guide is `README.md`; the generated index of all designs is
> `CATALOG.md`. Implemented designs live at `designs/<family>/<file>` — bare
> `poc_*.c` references in this doc resolve under `designs/`.

Catalog of text- and UI-driven display ideas for the dual-OLED split, grounded in
what the QMK / keyboard-OLED and 1-bit demoscene communities actually ship. Two of
the strongest are implemented as PoCs in this folder:

- `poc_typewriter.c` — typewriter reveal, marquee variants, split-half dialogue, countdown bar
- `poc_glitch.c` — scramble/glitch text, dithered fills, CRT scanlines, progress ring

All ideas assume the SDK in `sdk/` (5x7 font, `kso_draw_marquee_centered`,
`kso_sin32`), integer-only math, <= 2 KiB static writable data, <= 1 KiB stack.

Sources referenced below (found via web search):

- QMK OLED driver docs — https://docs.qmk.fm/features/oled_driver
- marekpiechut/qmk-animations — https://github.com/marekpiechut/qmk-animations
- 691175002/qmk-oled-animations (scrolling, WPM animations) — https://github.com/691175002/qmk-oled-animations
- mcurren/scramble-oled — https://github.com/mcurren/scramble-oled
- kbd.news "Cyberpunk OLED glitch" — https://kbd.news/Cyberpunk-OLED-glitch-1098.html
- r/ErgoMechKeyboards "Corne oled glitch aesthetic" — https://www.reddit.com/r/ErgoMechKeyboards/comments/qy6pns/
- rfdslabs/demoscene + termplasma (demoscene effects incl. scanline post-FX) — https://github.com/rfdslabs/demoscene , https://github.com/TheWingTheWong/termplasma
- ssd1306 Python driver `dither=True` — https://ssd1306.readthedocs.io/en/latest/python-usage.html
- Bayer 4x4 matrix references — https://pixelsynth.art/algorithms/bayer-4-4 , https://bitgrain.app/blog/bayer-2-bayer-4-bayer-8-dithering-...
- Adafruit GFX arc/progress-ring pattern — https://github.com/adafruit/Adafruit-GFX-Library , https://www.oledanimationmaker.com/blog/arduino-oled-dashboard-gauges-progress-bars.html
- QMK ping-pong scroll snippet pattern (scroll_pos/scroll_dir/pause) — QMK OLED driver docs community examples
- CSS typewriter `steps()` + blinking cursor — https://www.cssshowcase.com/snippets/animation/typewriter-text , https://reintech.io/blog/creating-typewriter-effect-with-css
- OLED countdown-timer projects (bar shrinks via `map(countdown,0,total,0,width)`) — https://www.therobbiewilliamssite.com/how-to-display-a-countdown-on-a-0-96-inch-i2c-oled
- WPM graph / key echo on CRKBD (Kyria keymap, brickbots PR) — https://github.com/qmk/qmk_firmware/pull/8056
- Per-half OLED rendering (is_left / is_keyboard_master) and per-half animations (Bongo Cat) — QMK docs; https://github.com/nwii/oledbongocat , https://www.reddit.com/r/MechanicalKeyboards/comments/1ic1cyi/
- "Decode/scramble" text effect naming — https://www.typeflow.studio/scramble-text-effect-maker , https://wordanimator.com/glitch-text-generator
- CRT scanline filter tools — https://effect.app/effects/crt-screen , https://vayce.app/tools/crt-screen-effect/

---

## Implemented in this wave

### 1. Typewriter reveal of `layer_name` / `last_key` — IMPLEMENTED (`poc_typewriter.c`)
- **One-liner:** a shell-like line types out character by character with a blinking block cursor, then holds and retypes.
- **Inspiration/source:** CSS `steps(n)` typewriter + `blink` cursor pattern (cssshowcase, reintech); terminal prompt UIs; QMK keymaps that echo the last key in a box (Kyria/brickbots PR #8056).
- **Feasibility:** trivial on 64x128 — 5x7 font, ~10 chars/line, one line per half. Very readable.
- **State fields:** `layer_name` (prompt line, left), `last_key` (response line, right), `now_ms` for the reveal clock.
- **Integer math:** `shown = min((now_ms / 150) % (len + HOLD), len)`; cursor at `x = 2 + 6*(prefix+shown)`, blink = `(now_ms/500) % 2 == 0`; fill_rect 5x7 for the block cursor.
- **Animation mode:** `balanced` — the reveal is time-driven, so it needs ~10 fps while active; throttling when idle is fine because position derives from `now_ms` (reproducible previews).
- **Implemented:** yes — `draw_typed()` + `tw_shown()` in `poc_typewriter.c`, left prompt `"> NAV█"`, right response `"< k█"` with a +900 ms offset.

### 2. Ping-pong marquee — IMPLEMENTED (`poc_typewriter.c`, left strip)
- **One-liner:** over-long text slides right until flush with the clip window, then slides back — bouncing instead of wrapping.
- **Inspiration/source:** the classic QMK OLED ping-pong scroll snippet (`scroll_pos`, `scroll_dir`, pause-at-ends) from the QMK OLED driver docs community examples.
- **Feasibility:** easy; needs per-glyph clipping against the strip (`draw_text_clip`).
- **State fields:** `layer_name` (or any long string), `now_ms`.
- **Integer math:** `max = text_w - clip_w`; `t = (now_ms/45) % (2*max)`; `off = t <= max ? t : 2*max - t`; text x = `clip_x + off`. Short text falls back to centered.
- **Animation mode:** `balanced` (time-driven scroll).
- **Implemented:** yes — `draw_pingpong()`; verified: `NAVIGATION_X` (71 px) visibly offset mid-bounce in the 60 px strip at now=9000, `NAV` centered.

### 3. Wrap marquee — IMPLEMENTED (`poc_typewriter.c`, right strip)
- **One-liner:** over-long text scrolls continuously off the left edge and re-enters from the right with a gap (the SDK helper).
- **Inspiration/source:** `kso_draw_marquee_centered` in `sdk/oled_canvas.h`; QMK scrolling-text keymaps (marekpiechut/qmk-animations, 691175002/qmk-oled-animations).
- **Feasibility:** trivial — one SDK call with a clip window.
- **State fields:** `layer_name`, `now_ms`.
- **Integer math:** inside the SDK: `shift = (elapsed_ms > 900 ? (elapsed_ms-900)/65 : 0) % (w + 18)`; two passes for wrap-around.
- **Animation mode:** `balanced`.
- **Implemented:** yes — right strip calls `kso_draw_marquee_centered(c, 3, 58, 41, lname, now_ms, true)`; verified scrolling with a 12-char layer name.

### 4. Glitch / scramble ("decode") text — IMPLEMENTED (`poc_glitch.c`)
- **One-liner:** characters resolve from random glyphs into real text in a looping reveal; during glitch windows even resolved chars flicker, and random horizontal slices of the frame get displaced.
- **Inspiration/source:** mcurren/scramble-oled; kbd.news "Cyberpunk OLED glitch"; r/ErgoMechKeyboards glitch-aesthetic threads; the "decode/cipher-scramble" caption effect (TypeFlow, wordanimator).
- **Feasibility:** good on 1-bit — needs a deterministic hash (`hash32`), a glyph charset, and a band-shift pass over the framebuffer (`kso_get_px`/`kso_px`).
- **State fields:** `layer_name`, `last_key`, `now_ms`.
- **Integer math:** `tick = now_ms/140`; `reveal = tick % (len+16)`; char `i` is scrambled when `i >= reveal` or (`glitch_window && hash32(i,tick)%3==0`), glyph = `GLYPHS[hash32(i,tick) % 21]`; slice band: `y0 = 6 + hash%110`, `h = 3 + hash%4`, `dx = hash%9 - 4`, copy pixels in the shift direction; fire slice when `hash32(now_ms/700, salt) % 4 == 0`.
- **Animation mode:** `balanced` (10 fps active makes glitches readable).
- **Implemented:** yes — `draw_scramble()` + `glitch_slice()` + `glitch_pass()` in `poc_glitch.c`; verified: normal vs scramble-window vs slice-window frames show different knockout glyph patterns and a displaced band.

### 5. CRT scanline overlay — IMPLEMENTED (`poc_glitch.c`)
- **One-liner:** post-pass that erases every 3rd scanline across the whole half, giving a retro-monitor stripe over text and art.
- **Inspiration/source:** CRT filter tools (effect.app, vayce.app) and demoscene post-processing scanlines (rfdslabs/demoscene, termplasma).
- **Feasibility:** trivial and cheap: `for (y = 2; y < 128; y += 3) erase row`.
- **State fields:** none (pure post-FX on `now_ms`-driven art).
- **Integer math:** `y % 3 == 2` rows cleared via `kso_px(c, x, y, false)`.
- **Animation mode:** `balanced` (applied on every render of `poc_glitch.c`).
- **Implemented:** yes — `crt_scanlines()`; visible in all glitch frames (rows 2,5,8,... blank).

### 6. Dithered shading fills (Bayer 4x4 ordered dither) — IMPLEMENTED (`poc_glitch.c`)
- **One-liner:** grayscale-looking fills on the 1-bit panel via the classic 4x4 Bayer threshold matrix — used for a gradient header and for data bars.
- **Inspiration/source:** ssd1306 Python driver's `dither=True`; Bayer 4x4 matrix docs (pixelsynth, bitgrain).
- **Feasibility:** excellent on 1-bit — 16 levels from a 16-byte const table, no float.
- **State fields:** `left_presses`, `right_presses`, `wpm` (bar/density levels), none for the background gradient.
- **Integer math:** `if (BAYER4[y&3][x&3] < level) px on`, `level` in 0..16; vertical gradient: `level = (h - j) * 16 / h`; WPM bar density: `level = wpm * 16 / 100`.
- **Animation mode:** `balanced`.
- **Implemented:** yes — `dither_rect()` / `dither_gradient_v()` in `poc_glitch.c`; verified: dense-at-top header panel, L/R press bars, WPM density bar.

### 7. Progress ring around an icon — IMPLEMENTED (`poc_glitch.c`, right half)
- **One-liner:** circular arc (2 px thick, starting at 12 o'clock, clockwise) around a keycap icon; arc length = `wpm/100`, remainder drawn as a dotted track.
- **Inspiration/source:** Adafruit GFX `drawProgressArc` pattern (per-degree pixel placement) and OLED dashboard gauge pages (oledanimationmaker).
- **Feasibility:** good — 32 steps around the circle mapped through `kso_sin32` (integer sin table), no trig.
- **State fields:** `wpm` (fill fraction), `last_key` (icon letter inside the keycap).
- **Integer math:** `frac32 = clamp(wpm,0,100) * 32 / 100`; for `a` in 0..31: `px = cx + sin32(a)*r/127`, `py = cy - sin32(a+8)*r/127`; draw if `a < frac32` (solid, plus r-1 for thickness) else if `a % 2 == 0` (dotted track).
- **Animation mode:** `balanced`.
- **Implemented:** yes — `progress_ring()` in `poc_glitch.c`; verified: wpm=87 → 27/32 solid arc; wpm=0 → dotted ring only, keycap shows last-key letter (or `K`).

### 8. Split-half dialogue (left = prompt, right = response) — IMPLEMENTED (`poc_typewriter.c`)
- **One-liner:** the two OLED halves play a conversation: left types `"> <layer>"`, right answers `"< <last key>"` with a time offset.
- **Inspiration/source:** per-half rendering in QMK (`is_left` / `is_keyboard_master`) and per-half animations popular on Corne/nice!nano (Bongo Cat on one side, stats on the other — nwii/oledbongocat, r/MechanicalKeyboards).
- **Feasibility:** trivial with `state->is_left`; the dialogue reads across the gap between the two physical displays.
- **State fields:** `is_left`, `layer_name`, `last_key`, `now_ms`.
- **Integer math:** same typewriter formula as #1, response offset by `+6*150 ms`; prompts/prefixes drawn literally.
- **Animation mode:** `balanced`.
- **Implemented:** yes — `render_left`/`render_right` in `poc_typewriter.c`.

### 9. Countdown timer bar — IMPLEMENTED (`poc_typewriter.c`, left bottom)
- **One-liner:** horizontal bar that drains over a 10 s window since the last keypress, with a seconds readout.
- **Inspiration/source:** OLED countdown/timer projects that shrink a bar via `map(remaining, 0, total, 0, width)` (therobbiewilliamssite et al.).
- **Feasibility:** trivial; reads well at 60x9 px.
- **State fields:** `last_press_ms`, `now_ms`.
- **Integer math:** `elapsed = now_ms - last_press_ms` (guard `last_press_ms > now_ms`); `remain = clamp(10000 - elapsed, 0, 10000)`; `fill = 58 * remain / 10000`; `secs = remain / 1000` printed as `"%02dS"`-style two digits.
- **Animation mode:** `balanced` (10 fps while active drains smoothly; idle throttle is fine — bar is full when idle).
- **Implemented:** yes — verified at elapsed=100 ms (bar ~full, "09S"), 9500 ms (3 px stub, "00S"), and `last_press_ms > now_ms` (guarded, full "10S").

---

## Not yet implemented — follow-up wave candidates

### 10. Key-clack flash (typewriter accent)
- **One-liner:** the prompt/response line (or a dedicated strip) inverts for one frame each time a new character appears / key is pressed — a "key echo flash".
- **Inspiration/source:** terminal key-echo UIs; Kyria-style last-key box (qmk PR #8056).
- **Feasibility:** easy. **Fields:** `last_press_ms`, `last_key`, `now_ms`.
- **Math:** `flash = (now_ms - last_press_ms) < 120`; if flash, draw the line inverted (`on=false` on a filled chip). **Mode:** `events` (redraws on keypress anyway; flash decays from `last_press_ms`). **Implemented:** no.

### 11. Marquee with dwell/easing (ping-pong plus pause at both ends)
- **One-liner:** like #2 but the text rests ~0.5 s at each end and eases in/out, instead of instantly reversing.
- **Inspiration/source:** the `OLED_SCROLL_PAUSE` pattern in the QMK ping-pong snippet; marquee easing in UI toolkits.
- **Feasibility:** easy. **Fields:** `layer_name`, `now_ms`.
- **Math:** cycle = `2*max + 2*PAUSE`; `t = (now_ms/45) % cycle`; if `t` in pause ranges hold at 0 or max, else triangle wave; optional ease: `off = off*off*(3*max - 2*off)/(max*max)` integer cubic. **Mode:** `balanced`. **Implemented:** no.

### 12. Vertical decode sweep (scramble + scanline combo)
- **One-liner:** a bright "scanline" sweeps top→bottom; scrambled text above the line is resolved, below it still random — the hacker-terminal decode.
- **Inspiration/source:** decode-effect generators (TypeFlow/wordanimator); demoscene scanline post-FX.
- **Feasibility:** good; combine `draw_scramble` with a per-row threshold instead of per-char reveal. **Fields:** `layer_name`, `now_ms`.
- **Math:** `sweep = (now_ms/40) % (h + 40) - 20`; char at row `y` is resolved iff `y < sweep`; draw a 1 px lit line at `y == sweep`. **Mode:** `balanced`. **Implemented:** no (only the per-char time reveal in #4).

### 13. Speech-bubble dialogue with typing indicator
- **One-liner:** extend #8 — prompt/response in rounded bubbles with pointer tails, plus an animated `...` "typing" indicator while the response is pending.
- **Inspiration/source:** chat UI patterns; per-half OLED avatar setups (Bongo Cat threads).
- **Feasibility:** good; `kso_fill_round_rect` + 2-3 px tail triangle; dots = `(now_ms/400)%4` count. **Fields:** `is_left`, `last_key`, `layer_name`, `now_ms`.
- **Math:** dot count `n = (now_ms/400) % 4`, draw `n` 2x2 dots. **Mode:** `balanced`. **Implemented:** no (plain lines only).

### 14. Layer-change screen flash
- **One-liner:** invert the whole half (or flash a border) for ~200 ms whenever the active layer changes.
- **Inspiration/source:** glitch-aesthetic keymaps (r/ErgoMechKeyboards), game "damage flash" UI.
- **Feasibility:** needs one byte of previous-layer state (static, well under the 2 KiB cap) since `kso_state_t` is stateless per frame. **Fields:** `layer`, `now_ms`.
- **Math:** `static uint8_t prev; bool changed = (s->layer != prev); prev = s->layer;` flash while `changed && (now_ms % 400) < 200`; invert = redraw everything with `on` flipped (or fill screen and knock out). **Mode:** `events` (layer changes are events). **Implemented:** no — statelessness constraint makes it the only idea needing persistent state; flag it in review.
