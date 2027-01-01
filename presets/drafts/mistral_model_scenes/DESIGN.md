# Mistral Model Scenes — concept, decisions, limitations

Companion document for `preset.json` / `oled/preset.c` / `README.md` in this
folder. Records what the preset is, why it is built this way, and what it
deliberately does not do.

## Concept

An animated OLED preset for Keebart split keyboards, designed as a companion
display while working with Mistral Vibe CLI:

- **Left display** — ten animated scenes drawn from the Mistral brand kit:
  the official pixel-cat emblem, Devstral, Codestral, Pixtral, Ministral,
  Magistral, Large 3, Medium 3, Voxtral and Timestral.
- **Right display** — live typing statistics with spring-eased motion
  (WPM + history graph, press counters, modifiers, locks, last key, layer).

The original goal was to change the left animation based on the model
currently used in Vibe CLI.

## Decision: model-following is impossible, so scenes rotate and switch manually

The preset ABI (`sdk/oled_preset.h`) passes the renderer a read-only
`kso_state_t` snapshot containing **keyboard state only**: layer, modifiers,
locks, WPM, press counters, `last_press_ms`, `now_ms`, layer name, last key.
There is no host-data channel — the firmware cannot know which model a CLI
on the host is running, and no QMK-side mechanism in this repo carries such
information to the display.

Therefore the preset implements the fallback:

- **Auto-rotation**: scene = `(now_ms / 30000 + scene_offset) % 5` — a new
  scene every 30 s, pure function of `now_ms`.
- **Manual switch**: a Ctrl+Alt+key press edge (detected via a
  `last_press_ms` change with `KSO_MOD_CTRL|KSO_MOD_ALT` held) advances the
  scene immediately and re-phases the auto timer. Plain presses and
  Ctrl-only presses do not advance (verified by test, see below).

If a host→keyboard data channel is ever added to the ABI, the scene
selection line is the single place to hook model detection into.

## Decision: playful motion personality, chosen from three candidates

Three complete candidate presets were built in parallel (arena method),
each with a different motion personality, then reviewed:

| Candidate | Personality | Verdict |
|-----------|-------------|---------|
| arena_playful | kinetic-soft: spring easing, overshoot, pouncing creatures | **chosen** — best match for "animated movements/creatures", most thoroughly verified |
| arena_premium | calm-sharp: slow eases, dither dissolves, restraint | too static for the brief |
| arena_energetic | kinetic-sharp: hard cuts, scanline wipes, strobes | most aggressive element (invert strobe) reads as alarm-like |

The winning motion language, adapted to the display's constraints
(1-bit, ≤10 fps, integer-only, 100 ms frame quantization):

- **Easing**: one integer spring everywhere (`v = v/2 + (target-d)/4`,
  ~9% overshoot, settles in ~10 frames) plus explicit overshoot keyframe
  tables for hops/pounces.
- **Base timing unit**: 100 ms frame; micro-interactions 2–3 frames.
- **Transitions**: 300 ms top-down wipe with a bright leading edge on every
  scene change (auto or manual).
- **Hierarchy**: one hero motion per scene; support = legs, tails, sparkles,
  cursors; texture = breathing bob, blinking cursor. Text stays readable.

## Decision: official brand geometry, not approximations

Brand research (mistral.ai/brand, simple-icons, Wikimedia) established:

- Mistral rebranded in **February 2025**; the current emblem is a compact
  **7×5 "abstract pixel cat"** built from horizontal bars. The existing
  `vibe_logo` draft uses a 5×5 mark from the older era — this preset uses
  the current grid, cell masks `{0x22, 0x36, 0x3E, 0x2A, 0x77}`
  (bit 6 = leftmost column), rendered at 3 px/cell (21×15) for the cat
  scene and 2 px/cell (14×10) on device screens.
- Model illustrations are official pixel-art icons; this preset traces
  1-bit interpretations of four of them: Devstral (code editor window with
  M glyph), Codestral (retro computer with M on screen), Pixtral
  (camera/lens), Ministral 3 (flame creature on a pedestal).
- The brand rules explicitly sanction monochrome use ("Use monochrome on
  busy background"), which is what a 1-bit OLED requires.

## Decision: extension to ten scenes (round 2)

Five more scenes were added using additional official model icons, each
with one hero motion in the same playful language:

- **MAGISTRAL** (bookshelf cat): the middle book spine slides up and back
  (drawn live so it can move), cat blink + tail flick.
- **LARGE 3** (mountain): filled triangle with the emblem M cut out at the
  peak; a cloud drifts across the sky and snowflakes fall to the slope
  line (computed per column) or the floor beside the mountain.
- **MEDIUM 3** (bird): the sprite is blitted in two parts so only the bird
  bobs while branch/rainbow/ground stay anchored; tail-flick pixels are
  drawn outside the body silhouette (lit-on-lit would be invisible) and a
  dark gap sweeps the rainbow strip.
- **VOXTRAL** (microphone): sound-wave bars on both sides with a traveling
  dark gap (a pulse moving outward).
- **TIMESTRAL** (hourglass): the sprite is vertically symmetric, so the
  "flip" needs no mirroring — sand levels are computed in visual space
  (top always drains, bottom fills) and the level jump at the cycle wrap
  reads as the flip, accented by a 200 ms squash.

The header scene-dot row uses adaptive spacing (`64/(N+1)` clamped to
5..7 px) so ten dots fit the 64 px width; scene names stay <= 9 chars.

## Decision: arena confinement and chrome integrity (review round)

An adversarial review round (code-reviewer + interrogator subagents, findings
proven by simulation and by runs against the real compiled code) found and we
fixed:

- Scene drawing is **clipped to the arena frame** after every dispatch
  (margin columns x=0/x=63 cleared, border repainted), so the Devstral window
  slides in from behind the frame instead of drawing over the screen margins.
- The **wipe transition is confined to the arena interior** (x 2..61, down to
  the floor row); the border chrome stays lit during the 300 ms reveal.
- The yarn ball center is **clamped by its current radius** so the pulsing
  circle never touches the frame.
- **One press = one scene advance**: the manual switch counts from the
  previously displayed scene and restarts the 30 s auto phase (epoch), so a
  Ctrl+Alt press landing exactly on an auto boundary no longer skips a scene.
- Floor convention unified on `AR_FLOOR` (110, the last interior row; the
  border occupies rows 18 and 111); the Pixtral bounce span keeps its bottom
  row off the border, and corner hits flip the inversion like classic DVD
  screensaver behavior (parity includes an f/391 term).

## Verification evidence

- Strict compile clean: `gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic`
  (host gcc 14.2 in WSL) and `arm-none-eabi-gcc -Os -mthumb -mcpu=cortex-m0plus`
  (the RP2040 target).
- ARM target: writable statics **99 B / 2048** (`.data 8 + .bss 91`); all
  stack frames reported `static`, largest frame 96 B, deepest chain ≈ 256 B
  / 1024. Host `check.sh`: writable 113 B, max stack 224 B.
- Repo verifier `docs/oled-poc/check.sh`: compile clean, ink and motion
  checks pass on both displays. Its "idle" scenario reports BLANK — see
  limitations.
- Functional tests (custom single-process harness): plain press does not
  advance; Ctrl+Alt edge advances exactly once; scene stable afterwards; no
  double advance when pressing 100 ms before an auto boundary; auto fires
  exactly 30 s after a manual press; a press exactly ON a boundary yields the
  same header as the plain auto tick (hash-compared); burn-in blanks both
  displays at 60 s idle and still renders at 58 s.
- Pixel probes at the interrogator's exact repro timestamps (t=6600 yarn
  ball, t=34400 Devstral margin, t=98900/112700 Pixtral border, wipe frames
  t=30000/30100/30200): margins dark, border chrome intact, wipe interior
  erased — all PASS.
- Full sweep 0..150000 ms every 100 ms (1501 frames) under ASan+UBSan:
  margin columns dark and border lit on every frame — ALL PASS. A wrap-region
  run accidentally covered nearly the whole uint32 timer range (~43M frames)
  with the same result.
- Round 2 (ten scenes): full sweep extended to 0..300000 ms (3001 frames,
  the complete ten-scene cycle) — ALL PASS; all five new scenes rendered
  headlessly and visually inspected; wasm `--build-html` succeeds
  (23,395 bytes); ARM writable statics unchanged at 99 B (new scenes add no
  writable statics), max stack frame 96 B; switching/boundary/auto-rotation
  tests re-run and pass (scene count is generic in the switching logic).

## Limitations

1. **No model detection** — see the decision above; scenes rotate on a
   timer and switch manually instead of following the active Vibe CLI model.
2. **Sprites are 1-bit interpretations**, not pixel-exact reproductions of
   the official color icons (which use 20×20–40×40 grids and multi-color
   palettes). The emblem grid is exact; the model icons are traced
   silhouettes.
3. **Drafts are invisible to repo tooling and CI** — `build.py`,
   `gallery.py` and the GitHub workflows only enumerate `presets/official`
   and `presets/community`. All validation above was run locally; promoting
   this preset to `presets/community/` would subject it to the full
   pipeline (schema → strict compile → 2 KiB static check → ARM stack
   estimate → firmware build).
4. **`check.sh` idle scenario quirk**: it renders "idle" with
   `now_ms=1000` but `last_press_ms=7800` (press in the future), which
   underflows the standard uint32 burn-in guard and blanks the frame. The
   accepted `vibe_logo` draft fails this scenario identically; real
   firmware always has `last_press_ms <= now_ms`. The guard matches the
   repo convention deliberately.
5. **Render-time sampling**: the manual-switch edge samples `mods` at render
   time, not press time — a Ctrl+Alt chord fully released before the next
   render is missed. In practice the firmware redraws immediately on input
   events, so the press-event redraw captures the held mods; the preset
   depends on that cadence (documented in the code comment). Statics are
   function-local and only touched on their own display's render call
   (dispatch on `is_left`); the right display additionally guards state
   updates with a `new_frame` check, verified idempotent across duplicate
   same-frame renders.
6. **Readability trade-offs**: the WPM number shows the spring-eased value
   (overshoots ~9% for ~1 s after changes); the left footer alternates
   layer name with the `C+A>NEXT` hint (layer name visible ~50% of the
   time); `last_key` is clipped to 4 chars; the SDK marquee scrolls
   continuously rather than 100 ms-quantized.
7. **Scene offset wrap**: `scene_base`/`epoch_ms` are uint32; after ~4
   billion manual presses or ~49.7 days of uptime the arithmetic wraps
   (defined behavior, cosmetic only — mod-5 scene arithmetic still holds,
   verified by sweep across the timer wrap).
8. **`// Animation: always`** requests the continuous render cadence; on
   battery-powered boards this costs more power than `balanced` while the
   burn-in guard is inactive.
9. **Wasm preview shim**: the standalone HTML build (`preview.py
   --build-html`) compiles the preset with clang against a minimal shim
   `string.h` that declares only `memset`, `memcpy`, `strlen`, `strcmp`
   and `strncpy` — `strncmp` is **not** available, so the preset compares
   keys with a local `str_eq` helper instead. Native gcc and the ARM
   firmware build have full libc, so this only matters for the wasm
   preview path (verified by running the exact `--build-html` command).

## Trademark

Mistral and the Mistral logo are trademarks of Mistral AI. The marks are
used here as a fan-made keyboard decoration; this preset is not affiliated
with or endorsed by Mistral AI.
