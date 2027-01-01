# OLED animation catalog — a 64x128 Sofle Choc Pro half

The shared idea space for `docs/oled-poc/`: every design is one standalone `.c`
file under `designs/<family>/` that implements `kso_preset_render()`, so designs
can be written and reviewed in parallel without sharing state. The index at the
bottom is generated from the files themselves (`python docs/oled-poc/index.py`),
so it stays true while several authors add designs. `README.md` is the folder
guide (ABI, verification, next steps); the topic catalogs (`weather.md`,
`space.md`, …) are the research notes behind whole family groups — see
"Research docs" below.

Canvas: 64x128 monochrome, one SSD1312 page per half, 5x7 font, integer math only.
Anything that would need grey levels, colour or more than ~10 fps is expressed as
shape, dither or phase animation instead.

## Folder layout

- `designs/<family>/poc_*.c` — all designs, grouped by family (table below).
- `html/<family>/` — rendered preview pages, one per design (`build_html.py`).
- `harness.c`, `sequence.c` — headless frame renderers (one frame per process /
  a frame sequence in one process).
- `check.sh` — per-file verifier; `index.py` — regenerates the index in this file.
- `pbm_ascii.py`, `render_png.py` — frame dump tools; `organize_designs.py` —
  moves new flat files into `designs/<family>/`.

## Design families

Fifteen directories under `designs/`, 316 files. They differ in what they cost
and in how they fail:

| Directory | # | What it holds | Research doc |
| --- | --- | --- | --- |
| `designs/status/` | 29 | `events`-mode information displays: layer stack, mod matrix, clock, battery, heat grid, ticker… | `status-telemetry.md`, `text-ui.md` |
| `designs/instruments/` | 20 | Typing-driven gauges: VU meter, spectrum, tachometer, dial, radar, sonar, seismograph… | `status-telemetry.md` |
| `designs/reactive/` | 11 | Keypress/typing-reactive effects: ripples, comet trail, screen shake, DVD bounce… | `typing-reactive.md` |
| `designs/games/` | 19 | Self-playing attract loops with sprites and score: snake, tetris, invaders, pong, pinball… | `games.md` |
| `designs/ambient/` | 36 | Living scenes that don't demand attention: ocean, aurora, fireflies, campfire, space vistas… | `space.md`, `ocean.md`, `weather.md`, `seasonal.md` |
| `designs/weather/` | 11 | Rain, storm, snow, wind, fog, glyph rain… | `weather.md` |
| `designs/seasonal/` | 14 | Holiday scenes: xmas, halloween, valentine, easter, diwali… | `seasonal.md` |
| `designs/scenes/` | 12 | UI/CRT/VN/dialogue scenes: typewriter, glitch, retro terminal, visual-novel box… | `text-ui.md` |
| `designs/demoscene/` | 44 | Plasma, tunnel, wireframe 3D, raycaster, cracktro, matrix rain, fractals… | `turtle-animations.md` |
| `designs/math/` | 28 | Math-animation ports: lorenz, mandelbrot, epicycles, L-systems, phyllotaxis… | `math.md` |
| `designs/dune/` | 13 | Original Dune-homage scenes (procedural geometry only — no franchise sprites or logos) | — |
| `designs/star-wars/` | 14 | Original Star-Wars-inspired homages (same rule: no sprites, logos, insignia) | — |
| `designs/warhammer-40k/` | 14 | Original Warhammer-40k-inspired scenes (same rule) | — |
| `designs/marvel/` | 13 | Original Marvel-inspired geometric pieces (same rule) | — |
| `designs/minecraft/` | 38 | Original Minecraft-inspired blocky scenes — no copied textures or sprite bitmaps (same rule) | `minecraft.md` |

Cadence still decides power: `events` designs redraw only on key/status change
(lowest power), `balanced` runs ~10 fps while active and throttles when idle,
`always` runs 10 fps while awake. Deciding the cadence at the start matters more
than the drawing code: an `events` design that secretly needs `now_ms` burns
power for nothing, and an `always` design that only changes on keypress is a
status display wearing an animation's coat.

## Conventions every file follows

- First line, first bytes: `// Animation: events|balanced|always` — that token is
  what selects the redraw cadence, so a file without it is not a valid preset.
- One file implements `void kso_preset_render(kso_canvas_t *c, const kso_state_t *s)`
  and nothing else non-`static`. It lives at `designs/<family>/poc_<name>.c`.
  Header block: `PoC <n> — "<Name>" (OLED 64x128, Sofle Choc Pro)` plus what the
  left and right halves show.
- `#include "oled_canvas.h"` only. No `<stdio.h>`, `<stdlib.h>`, `<math.h>`, no heap,
  no floating point, no sleeps, no device access.
- Left and right halves are different compositions, never the same drawing scaled.
- Time comes from `s->now_ms` with unsigned wrap-safe subtraction; typing comes from
  `last_press_ms`, `last_key`, `wpm`. `wpm` drives intensity, never layout.
- Deterministic: same `now_ms` plus same state produces the same frame, so frames can
  be diffed by a headless harness.
- Bounded: `static` arrays only, `<= 2 KiB` writable statics, `<= 1 KiB` stack in any
  render path, no `%` by a value that can be 0.
- Strict compile, zero warnings:
  `gcc -std=c11 -O2 -Wall -Wextra -Werror -Wpedantic -I sdk -c <file>`.

The `PoC <n>` header numbers are per-author and not globally unique — several
sessions worked in this folder at the same time. The file name is the identity; the
number is provenance only.

## Verification

- `docs/oled-poc/check.sh <file...>` (no argument: every `designs/*/poc_*.c`) compiles with the
  repo's strict flags, links against `harness.c`, renders both halves for idle, typing
  and three later frames (+300 ms, +1.3 s, +4 s), and reports ink coverage,
  frame-to-frame motion, writable statics and stack use. A design whose motion cannot
  be seen across separate processes (it carries its own simulation state) is replayed
  twelve times inside one process by `sequence.c` before the check gives up on it.
  It needs `gcc`; on this machine that is WSL Debian:

  ```sh
  MSYS_NO_PATHCONV=1 wsl -d Debian -e bash \
      /mnt/c/Users/benja/projects/keebart-display-presets/docs/oled-poc/check.sh
  ```

- `docs/oled-poc/render_png.py out.png frame.pbm [scale]` turns a harness frame into
  a PNG with white ink on black, `scale` times larger, for eyeballing a layout
  without a keyboard.
- `docs/oled-poc/index.py` rebuilds the index below; `--check` fails when it is stale.

A design is done when the strict compile is clean, both halves render with sane ink
coverage (not blank, not a filled rectangle), an `always`/`balanced` design visibly
changes within four seconds, writable statics stay under 2 KiB and stack stays under
1 KiB.

## How the folder grew

The designs were produced by parallel workers, one family group each, all writing
separate files in the same checkout: ambient (lava lamp, aquarium, fireflies,
aurora), arcade (snake, tetris, invaders, pong), sci-fi (radar, digital rain,
wireframe, oscilloscope), weather (rain, storm, autumn, wind), instruments (VU,
spectrum, metronome, dial), status (stat sheet, layer stack, modifier matrix,
session clock, heat grid, sparkline, goal ring, coffee break), seasonal (spring,
pumpkin, hearts, holiday lights), zen (breathing, ripple, moire, hex wave), games
(endless runner, gap flyer, micromouse, boids), feedback (combo, streak, key echo,
ticker), math (28 math-animation PoCs, one file per parallel agent, `poc_math_*.c`, research doc `math.md`) — plus the designs other sessions contributed to the same folder. Every file
that arrived this way was held to the same contract above, and `check.sh` is what
decided whether it stayed. Later sessions moved the flat files into the
`designs/<family>/` directories above (`organize_designs.py`).

## Research docs

Each topic catalog below records the web-grounded idea space for its family
group: per idea, the cited inspiration, feasibility on 64x128 1-bit, the
`kso_state_t` fields it reacts to, the integer-only math sketch, the chosen
animation mode, and whether a `poc_*.c` implements it. File references in these
docs are bare names; they resolve under `designs/` (see the index below).

| Doc | Covers | Family dirs |
| --- | --- | --- |
| `weather.md` | Rain, storm, snow, wind, fireflies, clouds | `weather/`, `ambient/` |
| `space.md` | Aurora, warp starfields, planets, meteors | `ambient/`, `demoscene/` |
| `ocean.md` | Underwater scenes, fish, bubbles, jellyfish, sonar | `ambient/` |
| `seasonal.md` | Holiday and cozy scenes | `seasonal/`, `ambient/` |
| `status-telemetry.md` | Status displays, clocks, battery, heat, gauges | `status/`, `instruments/` |
| `typing-reactive.md` | Ripples, trails, shake, key echo | `reactive/` |
| `games.md` | Attract-mode mini-games | `games/` |
| `text-ui.md` | Marquees, typewriter, glitch, CRT, progress UI | `scenes/`, `status/` |
| `math.md` | Math animations (manim/3Blue1Brown ports) | `math/`, `demoscene/` |
| `turtle-animations.md` | Pattern map from the TurtleAnimations repo | cross-cutting (`demoscene/`, `math/`, `ambient/`) |
| `minecraft.md` | Minecraft-themed blocky scenes and HUD ideas | `minecraft/` |
| `minecraft.md` | Minecraft mobs, blocks, redstone, dimensions, HUD, gameplay loops | `minecraft/` |

## Index

<!-- BEGIN GENERATED INDEX -->

| File | Mode | Design | What it shows |
| --- | --- | --- | --- |
| `designs/ambient/poc_aquarium.c` | `always` | Aquarium | Two tanks, both driven entirely by now_ms: fish sweep a ping-pong track, weeds sway from a planted base, bubbles clim... |
| `designs/ambient/poc_aurora.c` | `balanced` | Aurora | Each curtain is drawn column by column: the band top is the sum of two sines and the band below it is a dotted run at... |
| `designs/ambient/poc_beehive.c` | `balanced` | Beehive | Left: a skep hive with an entrance arch and 6 bees on elliptical orbits around the entrance (orbit speed = wpm, 2-fra... |
| `designs/ambient/poc_bongocat.c` | `balanced` | Bongo Cat | The slammed paw alternates with the parity of (left_presses + right_presses), so fast typing reads as drumming |
| `designs/ambient/poc_breath.c` | `balanced` | Breathing Guide | A 4 s inhale, 4 s hold and 4 s exhale cycle is read straight out of now_ms, so the guide keeps time without storing a... |
| `designs/ambient/poc_butterflies.c` | `balanced` | Meadow Butterflies | Left: a big butterfly wandering a Lissajous path with a 2-frame wing flap (flap rate = wpm) over swaying grass and a... |
| `designs/ambient/poc_campfire.c` | `always` | Campfire | Cozy campfire at night, fully deterministic from now_ms |
| `designs/ambient/poc_chibiface.c` | `balanced` | Chibi Mood Face | A chibi face whose expression follows typing energy (wpm + recency): idle smile, happy ^^, fast > <, and strained >_<... |
| `designs/ambient/poc_chibiwalk.c` | `balanced` | Chibi Stroll | Poles and marquees are driven by now_ms |
| `designs/ambient/poc_desert.c` | `balanced` | Desert Night | A quiet desert night: stars twinkle, a crescent moon hangs over the saguaros, and every recent key press streaks a fr... |
| `designs/ambient/poc_fire.c` | `always` | Doom Fire | Classic doom-fire heat spread: a 32x48 grid of heat cells (2x2 px each) fills the lower 96 px of the display; the top... |
| `designs/ambient/poc_fireflies.c` | `balanced` | Fireflies at Dusk | Every firefly rests on a hash-seeded base point and drifts on two independent sine waves, while a third sine blinks i... |
| `designs/ambient/poc_fireflies_glow.c` | `balanced` | Glow Swarm | Every firefly owns a hashed seed that fixes its Lissajous amplitude, phase and blink, so one state snapshot plus one... |
| `designs/ambient/poc_fireworks.c` | `always` | Sylvester Fireworks | Left:  twinkling starfield + two rockets that launch, rise and burst |
| `designs/ambient/poc_fountain.c` | `balanced` | Fountain | Several particle streams launch from the bottom center and fly ballistic under gravity, fading with age |
| `designs/ambient/poc_galaxy.c` | `always` | Galaxy | Each of the 48 stars has its orbit (radius, angular period, phase, spiral arm) derived by hashing its index, so every... |
| `designs/ambient/poc_jelly.c` | `balanced` | Jellyfish | Deep-sea jellyfish with a pulsing bell and lagging tentacles, deterministic from now_ms |
| `designs/ambient/poc_kaomoji.c` | `balanced` | Kaomoji Mood Board | A mood board of kaomoji drawn in the 5x7 font |
| `designs/ambient/poc_kirakira.c` | `balanced` | Kirakira Sparkles | A recent keypress flashes every sparkle to full size; wpm scales how many sparkles are out |
| `designs/ambient/poc_lavalamp.c` | `always` | Lava Lamp | Wax blobs drift inside a glass tube, merging where they touch and splitting when they part again |
| `designs/ambient/poc_lighthouse.c` | `balanced` | Lighthouse | wpm sets the rotation speed of the lamp beam; a recent key press flares the lamp |
| `designs/ambient/poc_lotus.c` | `always` | Lotus of Life | Always-animated ring of equal circles, inspired by Torus/lotusOf_life.py in AaricaMatrix/TurtleAnimations: circle cen... |
| `designs/ambient/poc_metaballs.c` | `always` | Metaball Lava Lamp | Always mode: the lamp never parks; every pixel derives from now_ms alone, so a frame is a pure function of (state, no... |
| `designs/ambient/poc_meteor.c` | `always` | Meteor Shower | Night sky: hashed twinkling stars plus meteors that spawn in 800 ms hash-of-time buckets and streak diagonally; meteo... |
| `designs/ambient/poc_moon.c` | `balanced` | Moon Phase | A 60 s cycle stands in for the 29.5 d synodic month |
| `designs/ambient/poc_nature.c` | `balanced` | Press Garden | The renderer is stateless and deterministic from the state snapshot and now_ms; typing energy opens the flower, while... |
| `designs/ambient/poc_ocean.c` | `balanced` | Ocean | An ocean scene split across the two halves, deterministic from now_ms |
| `designs/ambient/poc_oceandream.c` | `balanced` | Ocean Dream | Every pixel is a pure function of (state, now_ms) — nothing is remembered between frames, so rendering is fully deter... |
| `designs/ambient/poc_pixelpet.c` | `balanced` | Pixel Pet | The pet itself sleeps after 5 s without a keypress and wakes on the next one |
| `designs/ambient/poc_sleepingcat.c` | `balanced` | Sleeping Cat | Awake = last press within 3 s (wrap-safe subtraction) |
| `designs/ambient/poc_space.c` | `always` | Space Orbit Postcard | Every pixel derives from now_ms and the state snapshot |
| `designs/ambient/poc_sunrise.c` | `balanced` | Sunrise Panorama | The two halves are the west and east halves of one 128-px-wide sunrise vista: total key presses lift the sun higher a... |
| `designs/ambient/poc_sunset.c` | `balanced` | Sunset & Power Lines | Anime silhouette scene: a banded sun sinking behind the ground line, a telephone pole with catenary wires (integer pa... |
| `designs/ambient/poc_synthwave.c` | `always` | Outrun Grid | Always-on synthwave sunset, fully stateless: every pixel derives from now_ms (and wpm on the right half), so the same... |
| `designs/ambient/poc_volcano.c` | `always` | Volcano | Left: mountain silhouette with a glowing crater, a flickering lava channel down the slope, and smoke puffs rising |
| `designs/ambient/poc_waterfall.c` | `always` | Waterfall | wpm sets the flow speed of the water; a recent key press drops a stone into the pool (expanding ripple) |
| `designs/demoscene/poc_arcweave.c` | `always` | Arc Weave | Always-animated weave, inspired by legacy/arc_weave.py in AaricaMatrix/TurtleAnimations: each step draws circle(i,-30... |
| `designs/demoscene/poc_cardioid.c` | `always` | Cardioid | Crescent cardioid after TurtleAnimations legacy/crescent_cardioid.py: polar r = a*(1+cos(theta)) plus an inner twin p... |
| `designs/demoscene/poc_compass.c` | `balanced` | Compass | Inspired by TurtleAnimations legacy/starburst_orbit.py (rotating orbit sweep) and legacy/golden_spirograph.py (nested... |
| `designs/demoscene/poc_cube.c` | `always` | Wireframe Cube | Every frame is a pure function of now_ms — no persistent statics, no sleeps, no time calls — so the same snapshot alw... |
| `designs/demoscene/poc_dancer.c` | `always` | Dancer | Each step walks fd(c) then lt(phi) with c scaled by 0.793 and phi ≈ 9.06 deg, drawing a shrinking rotated triangle pe... |
| `designs/demoscene/poc_dna.c` | `balanced` | DNA Helix | A stateless phase clock turns faster with WPM and winds down to a near-stop after ten seconds without a keypress |
| `designs/demoscene/poc_dodecahedron.c` | `always` | Dodecahedron | The dodecahedron — 20 vertices, 30 edges, 12 pentagonal faces — turns from now_ms alone through the 32-step sine tabl... |
| `designs/demoscene/poc_dragon.c` | `balanced` | Dragon Curve | Left:  the dragon polyline growing from the lower middle of the panel, with the order label and a head dot |
| `designs/demoscene/poc_flowfield.c` | `always` | Flow Field | The arrow direction at (x, y) comes from sin/cos of x, y and t, all integer via the 32-step sine table: vx = sin(3y +... |
| `designs/demoscene/poc_flythrough.c` | `always` | Flythrough | 3D starfield flythrough after TurtleAnimations projections/perspective.py: 60 stars with hashed integer coordinates,... |
| `designs/demoscene/poc_globe.c` | `always` | Wireframe Globe | A sphere wireframe — five latitude rings plus four longitude meridians — spinning from now_ms alone through the 32-st... |
| `designs/demoscene/poc_gyro.c` | `always` | Gyroscope | Three nested gimbal rings — radii 40, 30, 20 — each turning on its own pair of axes from now_ms alone through the 32-... |
| `designs/demoscene/poc_harmonograph.c` | `always` | Harmonograph | Inspired by TurtleAnimations legacy/oscillator.py and legacy/oscillator2.py (a sum of sines under a slow decay envelo... |
| `designs/demoscene/poc_hexwave.c` | `always` | Hex Wave | A travelling sine lifts hexagon outlines out of a faint lattice, so each frame is one phase number per cell on top of... |
| `designs/demoscene/poc_icosahedron.c` | `always` | Icosahedron | The icosahedron — 12 vertices sitting on three golden rectangles, 30 edges — turns from now_ms alone through the 32-s... |
| `designs/demoscene/poc_iso.c` | `always` | Iso Grid | Pulsing isometric diamond grid after TurtleAnimations projections/viewport.py: a staggered lattice where every diamon... |
| `designs/demoscene/poc_julia.c` | `balanced` | Julia | Left:  the full Julia set in a 64x64 window, x in [-1.5, 1.45], y in [-1.25, 1.2], banded escape counts with rotating... |
| `designs/demoscene/poc_kaleido.c` | `always` | Kaleidoscope | 8-fold mirrored mandala: one dot on a Lissajous path with a short trail is folded across the four axes (4 rotations x... |
| `designs/demoscene/poc_life.c` | `balanced` | Conway's Life | Conway's Game of Life on a 32x64 torus, one cell = 2x2 px, so the colony covers the whole canvas |
| `designs/demoscene/poc_lissajous.c` | `balanced` | Lissajous Keys | Inspired by TurtleAnimations interactive/lissajous_controller.py — the last key seeds a = (seed%7)+2, b = (seed%5)+3,... |
| `designs/demoscene/poc_lsystem.c` | `balanced` | L-System Plant | Left:  the growing plant, auto-fitted into the panel, with a tip dot |
| `designs/demoscene/poc_mandala.c` | `balanced` | Orbital Flower Mandala | Balanced cadence |
| `designs/demoscene/poc_mandelbrot.c` | `balanced` | Mandelbrot | Left:  the full set, x in [-2.2, 0.8], y in [-1.25, 1.25], banded escape counts over a drifting window, with max-iter... |
| `designs/demoscene/poc_matrix.c` | `always` | Digital Rain | Every column derives speed, phase and tail length from its own hash, so the curtain never lines up; wpm shortens the... |
| `designs/demoscene/poc_mobius.c` | `always` | Mobius Strip | A parametric Mobius strip — half-twist band, radius 30, half-width 12 — tumbling from now_ms alone through the 32-ste... |
| `designs/demoscene/poc_moire.c` | `always` | Moire | Two lattices whose pitches differ by one pixel drift against each other; the beat between them is the wide band that... |
| `designs/demoscene/poc_octahedron.c` | `always` | Octahedron | Both solids turn from now_ms alone through the 32-step sine table, with cos(p) read as sin(p + 8), and a perspective... |
| `designs/demoscene/poc_orbitwell.c` | `balanced` | Orbit Well | 24 particles ride analytic orbits around the center; the gravity well depth grows with recent typing: depth = f(now_m... |
| `designs/demoscene/poc_outrun.c` | `balanced` | OutRun Road | Pseudo-3D highway drawn one scanline at a time, deterministic from now_ms |
| `designs/demoscene/poc_phyllotaxis.c` | `balanced` | Phyllotaxis | Golden-angle sunflower after TurtleAnimations legacy/sunburst_spiral.py and legacy/colorburst_sunflower.py — seed n s... |
| `designs/demoscene/poc_plasma.c` | `always` | Plasma Field | Every pixel sums three interference waves from the 32-step integer sine table: |
| `designs/demoscene/poc_raycast.c` | `balanced` | Raycast Corridor | Wolfenstein-style raycaster: 64 wall columns cast by DDA over a 16x16 torus map, Bayer-dither shading on y-side walls... |
| `designs/demoscene/poc_rose.c` | `always` | Rose | Rhodonea rose r = cos(k*theta) with k cycling 2..7 so the petal count morphs (k odd -> k petals, k even -> 2k petals)... |
| `designs/demoscene/poc_scroller.c` | `always` | Cracktro Scroller | Always-animated at ~10 fps: pure demo-scene eye candy, stateless and fully deterministic from now_ms + the live state... |
| `designs/demoscene/poc_spirograph.c` | `always` | Spirograph | Inspired by TurtleAnimations legacy/golden_spirograph.py and legacy/geometricRainbow_wheel.py (circle(40+i*5, 90) arc... |
| `designs/demoscene/poc_starfield.c` | `always` | Warp Starfield | Always-animated at ~10 fps while awake: 40 hashed stars fall through a bounded z range and project outward from the c... |
| `designs/demoscene/poc_tesseract.c` | `always` | Tesseract | A 4D hypercube — 16 vertices, 32 edges — turning from now_ms alone: the vertices rotate in two independent 4D planes... |
| `designs/demoscene/poc_tetra.c` | `always` | Star Tetrahedron | Two interpenetrating tetrahedra (merkaba) spinning as an integer 3D wireframe, inspired by legacy/star_tetrahedron.py... |
| `designs/demoscene/poc_torus.c` | `always` | Torus Vortex | Integer 3D wireframe of a torus, inspired by Torus/torus_vortex.py in AaricaMatrix/TurtleAnimations: major radius R,... |
| `designs/demoscene/poc_tunnel.c` | `always` | Hyperspace Tunnel | Always-animated, fully stateless: every pixel is a pure function of (state, now_ms), so the same inputs always render... |
| `designs/demoscene/poc_warp.c` | `always` | Hyperspace | Warp-speed starfield, fully deterministic from now_ms, always-animated at ~10 fps |
| `designs/demoscene/poc_warpstar.c` | `always` | Warp Starfield | Always-animated at ~10 fps while awake: a stateless 3D warp tunnel fully derived from now_ms — identical (state, now_... |
| `designs/demoscene/poc_wave.c` | `balanced` | Wave | The wave amplitude is driven by recent typing: time since last_press_ms and wpm |
| `designs/demoscene/poc_wireframe.c` | `always` | Wireframe | Two platonic solids tumbling on an integer-only 3D pipeline after TurtleAnimations projections/transform.py: rotate a... |
| `designs/dune/poc_dune_blade.c` | `balanced` | Blade Temper | All motion is procedural in now_ms plus the state snapshot; no animation state is retained |
| `designs/dune/poc_dune_caravan.c` | `always` | Moonlit Caravan | This original Dune-homage night scene is stateless and deterministic from now_ms plus the state snapshot |
| `designs/dune/poc_dune_cistern.c` | `balanced` | Sietch Cistern | Every pixel is derived from the state snapshot and now_ms; no simulation state is retained |
| `designs/dune/poc_dune_harvester.c` | `always` | Spice Harvester | Every frame is derived only from the state snapshot and now_ms; there is no persistent simulation state |
| `designs/dune/poc_dune_hook.c` | `balanced` | Maker Hook Rite | An original geometric maker hook performs over a dry ritual basin |
| `designs/dune/poc_dune_mirage.c` | `balanced` | Heat Mirage | Every pixel is derived from now_ms and the state snapshot; this file keeps no persistent state |
| `designs/dune/poc_dune_nav.c` | `balanced` | Foldspace Navigator | Every pixel is derived from now_ms and the state snapshot; there is no persistent state |
| `designs/dune/poc_dune_oath.c` | `balanced` | Catchment Oath | Every frame is a pure function of the state snapshot and now_ms; no persistent state |
| `designs/dune/poc_dune_ornith.c` | `always` | Ornithopter Patrol | Every frame is a pure function of the state snapshot |
| `designs/dune/poc_dune_shield.c` | `balanced` | Dune Shield Deflection | Every pixel is derived from the state snapshot |
| `designs/dune/poc_dune_stillsuit.c` | `balanced` | Stillsuit Recycler | A generic sealed desert suit reclaims water in a closed loop |
| `designs/dune/poc_dune_stone.c` | `balanced` | Stone Burner | Every pixel is derived from the state snapshot and now_ms; there is no persistent mutable state |
| `designs/dune/poc_dune_worm.c` | `always` | Sandworm Emergence | Every pixel derives from now_ms and the current state snapshot |
| `designs/games/poc_asteroids.c` | `always` | Asteroids | Self-playing Asteroids, closed-form in s->now_ms |
| `designs/games/poc_boids.c` | `always` | Boid Flock | Six boids on closed-form orbits: each boid's centre, radius and phase are hashed from its index, the whole flock drif... |
| `designs/games/poc_breakout.c` | `always` | Breakout | Self-playing breakout, closed-form in s->now_ms |
| `designs/games/poc_dino.c` | `balanced` | Dino Runner | The desert is a pure function of now_ms and the press counters — zero persistent state — so a clock jump just re-seed... |
| `designs/games/poc_flappy.c` | `always` | Gap Flyer | Self-playing Flappy-style gap flyer, fully closed-form in s->now_ms: the bird bobs on a 32-step sine at fixed x=14 wh... |
| `designs/games/poc_gap_flyer.c` | `always` | Gap Flyer | The bird bobs on one 32-step sine |
| `designs/games/poc_ghost.c` | `always` | Ghosts | Left shows the action; right shows pellets remaining (a cycle driven by now_ms), the score and a scrolling GHOST RUN... |
| `designs/games/poc_invaders.c` | `always` | Invaders March | Two rows of six invaders march side to side on the left half and drop a rank at each edge while bombs fall; the right... |
| `designs/games/poc_invaders_march.c` | `always` | Marching Invaders | Three bombs fall on their own modulo tracks, so they are spaced unevenly without any stored state |
| `designs/games/poc_maze.c` | `always` | Micromouse | An 8x8 maze whose walls come from hash32(seed, x, y, side); every 10240 ms the seed advances and a fresh maze is gene... |
| `designs/games/poc_micromouse.c` | `always` | Micromouse | The walls are two const bit tables, one byte per row: nine horizontal edges fit a byte, nine vertical edges do not, s... |
| `designs/games/poc_pacman.c` | `always` | Pac-Maze | A Pac-Man demake on a 15x13 maze of 4 px tiles |
| `designs/games/poc_pinball.c` | `always` | Pinball | A self-playing pinball table |
| `designs/games/poc_pong.c` | `always` | Pong Rally | Each half runs its own AI paddle that chases the ball with a speed limit, so rallies can be lost and re-served |
| `designs/games/poc_pong_rally.c` | `always` | Rally Pong | The x wave sweeps the net at x = 32 once every half period, so the rally counter is now_ms / 2200, taken analytically... |
| `designs/games/poc_runner.c` | `always` | Endless Runner | The runner, the obstacle track and the jump arc are read from the same clock, and the jump period equals the time one... |
| `designs/games/poc_snake.c` | `always` | Snake AI | An autonomous snake demo: a greedy demo-AI (seek the food, avoid walls and its own body, prefer moves that keep its t... |
| `designs/games/poc_snake_grid.c` | `always` | Grid Snake | The step index owns the game, so the same now_ms paints the same body: the hash of the step only orders the four cand... |
| `designs/games/poc_tetris.c` | `always` | Tetris | One piece at a time falls on a 200 ms tick, and all four rotations of the seven shapes come from a single 4x4 base mask |
| `designs/instruments/poc_cadence.c` | `balanced` | Cadence Gate | A marker falls toward the hit line once per WPM-derived gate |
| `designs/instruments/poc_combo.c` | `always` | Combo Meter | Always-animated typing gauge |
| `designs/instruments/poc_combo_meter.c` | `always` | Combo Meter | The charge comes from the press counters and is faded by the silence since last_press_ms, so it is a pure function of... |
| `designs/instruments/poc_dashboard.c` | `balanced` | Analog Dashboard | No persistent state at all: every pixel is a pure function of (state, now_ms), so frames diff cleanly and a now_ms ba... |
| `designs/instruments/poc_dial.c` | `balanced` | Dial | wpm maps monotonically onto a 180 degree scale, clamped at 150 |
| `designs/instruments/poc_ecg.c` | `balanced` | Heart Monitor | Every frame is a pure function of the state and now_ms — no persistent simulation state, so identical inputs always r... |
| `designs/instruments/poc_geiger.c` | `balanced` | Geiger Counter | Inspired by TurtleAnimations interactive/keyboard_fireworks.py (input-driven event sparks) and physics/particles.py (... |
| `designs/instruments/poc_level.c` | `balanced` | Spirit Level | Inspired by TurtleAnimations physics/forces.py (force balance) and physics/engine.py (fixed-step integration) |
| `designs/instruments/poc_metronome.c` | `balanced` | Metronome | Tempo follows wpm: 60 BPM at rest, 160 BPM flat out |
| `designs/instruments/poc_pomodoro.c` | `balanced` | Pomodoro | The 25:00 work / 5:00 break cycle is pure integer math on now_ms; the arc-filling loop follows the integer arc-sweep... |
| `designs/instruments/poc_radar.c` | `always` | Radar | A contact radar that reads only now_ms and wpm, so one state always paints one frame |
| `designs/instruments/poc_scope.c` | `balanced` | Oscilloscope | The gain follows wpm but never falls below 2 px, so the beam stays alive on an idle board |
| `designs/instruments/poc_seismograph.c` | `balanced` | Press Seismograph | A 32-event ring stores inter-press intervals |
| `designs/instruments/poc_sonar.c` | `balanced` | Sonar | Every pixel derives from now_ms and the press counters alone — no persistent statics, one state paints one frame |
| `designs/instruments/poc_spectrum.c` | `always` | Spectrum | Band heights mix sines running at different rates and are scaled by wpm through a 300 ms ease-out, so the analyser sw... |
| `designs/instruments/poc_streak.c` | `always` | Streak Flame | Always-animated |
| `designs/instruments/poc_tachometer.c` | `balanced` | WPM Tachometer | The needle holds at the reported WPM, then falls to rest over 800 ms after a 1200 ms idle timeout |
| `designs/instruments/poc_vumeter.c` | `always` | VU Meter | wpm sets a level target in half steps; a file-local needle follows it with a time-scaled step, so identical timestamp... |
| `designs/instruments/poc_waveform.c` | `balanced` | Typing Waveform | A scrolling oscilloscope trace whose impulses are derived by hashing 20 ms time buckets (never rand()); the last keyp... |
| `designs/instruments/poc_wind_streaks.c` | `always` | Wind Streaks | The left half is open air, the right half is a dune field measured by a speed ladder |
| `designs/marvel/poc_mv_armor.c` | `balanced` | Armor Power-Up | Every frame is derived from now_ms and the state snapshot; there is no persistent mutable state |
| `designs/marvel/poc_mv_gauntlet.c` | `always` | Gauntlet Snap | WPM shortens the common snap cycle; modifier bits flare the gem swatches |
| `designs/marvel/poc_mv_hammer.c` | `events` | Hammer Strike | Each press runs an 800 ms eased strike: a 200 ms ease-out wind-up (anticipation), a 200 ms ease-in drop into the grou... |
| `designs/marvel/poc_mv_portal.c` | `always` | Mystic Portal | Every frame is derived from now_ms and the state snapshot; there is no persistent mutable state |
| `designs/marvel/poc_mv_pow.c` | `events` | Comic POW! | Each snapshot picks a word from the press total and an age bucket from last_press_ms/now_ms: a recent press pops a st... |
| `designs/marvel/poc_mv_quantum.c` | `always` | Quantum Realm | This original geometric sci-fi homage uses no franchise sprite, logo, or insignia |
| `designs/marvel/poc_mv_sense.c` | `balanced` | Spider Sense | Every frame is derived from now_ms and the state snapshot; no persistent mutable state is kept |
| `designs/marvel/poc_mv_shield.c` | `always` | Shield Ricochet | An original geometric star disc follows a fixed 6400 ms boomerang cycle, with every pixel derived from the state snap... |
| `designs/marvel/poc_mv_signal.c` | `balanced` | Hero Signal | Every frame is stateless and deterministic from now_ms and the state snapshot |
| `designs/marvel/poc_mv_team.c` | `events` | Team Assembly | Four original geometric hero archetypes are outlined at rest and checkerboard-filled while their modifier is held: SH... |
| `designs/marvel/poc_mv_titan.c` | `always` | Cosmic Titan | Every frame is derived from now_ms and the state snapshot, with no retained mutable state and integer math only |
| `designs/marvel/poc_mv_villain.c` | `balanced` | Villain Glow | Every frame is derived from now_ms and the state snapshot; no mutable state is kept |
| `designs/marvel/poc_mv_web.c` | `balanced` | Web Sling | Every frame is derived from now_ms and the state snapshot; no persistent state is kept |
| `designs/math/poc_math_algebra.c` | `balanced` | Equation Solver | A linear equation aX+b=c is solved in three stacked steps (given, isolate the X term, divide), one step revealed ever... |
| `designs/math/poc_math_cellular.c` | `always` | Cellular Automata | Two 1-D Wolfram automata grow from a single center seed; every row is recomputed from row 0 each frame (bounded at 96... |
| `designs/math/poc_math_chladni.c` | `always` | Chladni Plate | u(x,y) = cos(n*pi*x/L)*cos(m*pi*y/L) + cos(m*pi*x/L)*cos(n*pi*y/L), every cosine read from kso_sin32(phase + 8) (32 s... |
| `designs/math/poc_math_clifford.c` | `always` | Clifford | (a,b,c,d) cycle through three parameter sets every 6 s of now_ms; Left always shows one set, Right the next one |
| `designs/math/poc_math_collatz.c` | `balanced` | Collatz Hailstone | The Collatz (hailstone) map is iterated in plain integers: n -> n/2 when even, n -> 3n+1 when odd, until n reaches 1 |
| `designs/math/poc_math_dpendulum.c` | `always` | Double pendulum | A chaotic double pendulum is integrated in fixed point (scale S = 1024, one full turn of an angle = 32*S raw units, g... |
| `designs/math/poc_math_epicycles.c` | `always` | Epicycles | Fourier epicycles in the spirit of the square-wave drawing: a chain of arms rotating head-to-tail, arm k with amplitu... |
| `designs/math/poc_math_euler.c` | `always` | Euler Identity | theta = pi * t with t = now_ms / 1600 ms, i.e |
| `designs/math/poc_math_fern.c` | `always` | Math Fern | A Barnsley fern grown by an iterated function system in Q8.8 fixed point (scale 256): four affine maps chosen per ste... |
| `designs/math/poc_math_fibonacci.c` | `balanced` | Fibonacci Spiral | The classic Fibonacci tiling grows one square per 0.8 s of now_ms - sides 1,1,2,3,5,8,13,21 packed into a 21x34 portr... |
| `designs/math/poc_math_flowfield.c` | `always` | Math Flowfield | F = ( sin32(3x + t/7), sin32(3y - t/11) ), components in [-127,127] |
| `designs/math/poc_math_graph.c` | `always` | Math Graph | Every ~2.5 s (from now_ms) the plotted function f morphs among SIN (kso_sin32), SQR (sum of three odd harmonics divid... |
| `designs/math/poc_math_harmonograph.c` | `always` | Harmonograph | A damped 2-D harmonograph (damped Lissajous): x(t) and y(t) are sums of two sine terms whose amplitude decays to zero... |
| `designs/math/poc_math_hilbert.c` | `always` | Hilbert + Dragon | Left reveals a Hilbert curve point by point with the standard iterative d2xy bit algorithm; right folds a Heighway dr... |
| `designs/math/poc_math_kaleidoscope.c` | `always` | Math Kaleidoscope | One master point p(t) rides a Lissajous-ish path built from two kso_sin32 phases advancing at incommensurate rates (n... |
| `designs/math/poc_math_knots.c` | `always` | Math Knots | Two torus knots ride the integer 3D pipeline from PoC 16: the (p,q) curve x=(2+cos(qt))cos(pt), y=(2+cos(qt))sin(pt),... |
| `designs/math/poc_math_lissajous.c` | `always` | Lissajous | The a:b frequency ratio cycles 1:1, 1:2, 2:3, 3:4, 5:4 (one 6 s dwell each) and the phase delta rotates slowly, so th... |
| `designs/math/poc_math_lorenz.c` | `always` | Lorenz Attractor | The Lorenz system (sigma=10, rho=28, beta=8/3) is re-integrated in fixed point from the fixed seed (1,1,1) on every f... |
| `designs/math/poc_math_mandelbrot.c` | `always` | Mandelbrot | Every frame is a pure function of (state, now_ms), so the harness can diff frames |
| `designs/math/poc_math_matrix.c` | `always` | Math Matrix | M(t) = R(t) * Sh(k) with R the 32-step rotation (a=d=cos, b=-sin, c=sin from kso_sin32, cos(p)=kso_sin32(p+8)) and Sh... |
| `designs/math/poc_math_phyllotaxis.c` | `always` | Phyllotaxis | Seed i sits at angle i * 137.5 deg, kept as 98/256 of a turn in a 256-step accumulator and mapped onto the 32-step si... |
| `designs/math/poc_math_pi.c` | `balanced` | Pi digits | The first 128 decimal digits of pi (leading 3 included) are baked in as one const string and both halves index into it |
| `designs/math/poc_math_recaman.c` | `always` | Recaman | a(0) = 0; a(n) = a(n-1) - n when that is positive and not yet seen, otherwise a(n) = a(n-1) + n |
| `designs/math/poc_math_rose.c` | `always` | Math Rose | One full turn is 32 phase steps of kso_sin32, so sweeping theta over [0, 32q) closes the curve exactly and k*theta re... |
| `designs/math/poc_math_sierpinski.c` | `always` | Sierpinski | Left is the chaos game: a tiny LCG (state = state*1103515245 + 12345, fixed seed) re-run from step 0 up to the curren... |
| `designs/math/poc_math_spirograph.c` | `always` | Spirograph | A pen at offset d rides a circle of radius r rolling inside a fixed circle of radius R: x = (R-r) cos t + d cos((R-r)... |
| `designs/math/poc_math_trigcircle.c` | `balanced` | Trig Circle | A unit-circle trig lesson driven entirely by now_ms: the angle sweeps one full turn per 6400 ms with ease-in-out (slo... |
| `designs/math/poc_math_ulam.c` | `always` | Ulam Spiral | The Ulam prime spiral is rebuilt from scratch every frame: numbers 1..N are placed on a square spiral (1 in the cente... |
| `designs/minecraft/poc_mc_advancement.c` | `balanced` | Advancement Toast | A toast card slides in from the top every 8 s with an icon and a title from a hashed list; a keypress within the last... |
| `designs/minecraft/poc_mc_beacon.c` | `balanced` | Beacon Beam | Left: a block pyramid fires a shimmering vertical beam into a starry sky with orbiting light motes; each keypress cyc... |
| `designs/minecraft/poc_mc_bossbar.c` | `balanced` | Boss Bar | Left: a top boss-bar panel with the scrolling name 'ENDER DRAGON' and a notched bar that drains as you type (each pre... |
| `designs/minecraft/poc_mc_breath.c` | `balanced` | Underwater Air | A simulated 40 s dive cycle derived from now_ms keeps the HUD underwater for 30 s: ten air bubbles pop one by one wit... |
| `designs/minecraft/poc_mc_brewing.c` | `balanced` | Brewing Stand | A three-bottle brewing stand: bubbles rise inside each bottle, the blaze-powder FUEL gauge is fed by the keypress cou... |
| `designs/minecraft/poc_mc_chorus.c` | `balanced` | Chorus Teleport | Left: a blocky player idles at one spot, bursts into poof particles and reappears at a hashed offset every few seconds |
| `designs/minecraft/poc_mc_creeper.c` | `balanced` | Creeper Fuse | Left: a blocky creeper head looms over a grass line, breathing while idle; a keypress swells it (the hiss), then a wh... |
| `designs/minecraft/poc_mc_daynight.c` | `balanced` | Day Night Cycle | Stateless: the 60 s cycle, the clock hands and the star twinkle are pure now_ms math |
| `designs/minecraft/poc_mc_desert.c` | `balanced` | Desert Mirage | Left: a ribbed cactus and a banded sun over wavy sand; heat-mirage lines shimmer above the ground while a tumbleweed... |
| `designs/minecraft/poc_mc_diamond_ore.c` | `balanced` | Diamond Ore Twinkle | Left: stone-block wall whose diamond-ore blocks hash-twinkle; the block under the crosshair gains one crack stage per... |
| `designs/minecraft/poc_mc_dust.c` | `always` | Redstone Dust Run | Left:  a redstone wire lies on a block grid and a signal pulse travels it, lighting each dust segment in turn with a... |
| `designs/minecraft/poc_mc_elytra.c` | `always` | Elytra Glide | Left: a banked cloud sea with drifting wind streaks, extra speed lines while typing is recent, and a right-edge altit... |
| `designs/minecraft/poc_mc_enchant.c` | `balanced` | Enchanting Table | Left: a levitating open book on an enchanting table with eight hashed glyph runes orbiting it; a keypress triggers a... |
| `designs/minecraft/poc_mc_end.c` | `always` | The End | Stateless: the dragon's flight, the beam sway and the starfield twinkle are all pure functions of now_ms |
| `designs/minecraft/poc_mc_enderman.c` | `balanced` | Enderman Teleport | Left: a tall thin figure with pale eyes stands on an end-stone line; on a slow cycle and again on each keypress it va... |
| `designs/minecraft/poc_mc_fallsand.c` | `always` | Falling Sand | Fully stateless — every grain and pile pixel is a pure function of now_ms, so grains pour forever and the pile profil... |
| `designs/minecraft/poc_mc_fishing.c` | `balanced` | Fishing | Left: a rod from the bottom-right casts a bobber onto a wavy water line; a keypress sends the bobber along an arc, th... |
| `designs/minecraft/poc_mc_ghast.c` | `always` | Ghast Wail | Left: a blocky ghast bobs in a nether sky, its mouth opens in a slow wail cycle with dangling swaying tentacles and a... |
| `designs/minecraft/poc_mc_hearts.c` | `balanced` | Health HUD | Health is a pure function of the state snapshot and now_ms — cumulative presses chip away half-hearts, a recent press... |
| `designs/minecraft/poc_mc_hotbar.c` | `balanced` | Hotbar & Items | The active layer selects the highlighted hotbar slot; a recent keypress triggers eased motion on the selection box, i... |
| `designs/minecraft/poc_mc_lava.c` | `always` | Lava Pool | Stateless; the burn clock runs faster as wpm climbs, so a typing burst makes the lava visibly rage |
| `designs/minecraft/poc_mc_lever.c` | `events` | Lever and Lamp | Left:  a lever on a stone base flips with the parity of total keypresses; ON raises the arm and lights the lamp, OFF... |
| `designs/minecraft/poc_mc_minecart.c` | `always` | Minecart Hill | Left:  a minecart with spinning spoked wheels rolls a rail that climbs a parabola hill and drops back down; cart spee... |
| `designs/minecraft/poc_mc_ocean.c` | `balanced` | Ocean Depths | Left: a bobbing surface wave with dithered light rays, a blocky fish crossing among rising bubbles; a fresh keypress... |
| `designs/minecraft/poc_mc_pickaxe.c` | `balanced` | Pickaxe Swing | Left: a pickaxe pivots from a top mount and sweeps an arc whose angle comes from time since the last keypress; the st... |
| `designs/minecraft/poc_mc_pig.c` | `balanced` | Pig Pen Pals | Left:  a pig with a square snout and a wagging curly tail; each keypress feeds it and floating hearts rise while the... |
| `designs/minecraft/poc_mc_piston.c` | `balanced` | Piston Push | Left:  a piston base drives a rod that extends and retracts on a slow cycle, shoving a block back and forth along the... |
| `designs/minecraft/poc_mc_portal.c` | `always` | Nether Portal | Stateless: every pixel is a pure function of now_ms and the state snapshot, so the swirl and the warp never drift |
| `designs/minecraft/poc_mc_rain.c` | `balanced` | Overworld Rainstorm | Left: slanted rain streaks fall over rolling hills with puddle ripple rings; every ~7 s a strike inverts the screen f... |
| `designs/minecraft/poc_mc_redstone_ore.c` | `balanced` | Redstone Pulse | Left: deepslate brick wall with embedded redstone ore whose glow radius follows press recency plus wpm and pulses ove... |
| `designs/minecraft/poc_mc_skeleton.c` | `balanced` | Skeleton Archer | Left: a blocky skeleton (skull, ribs, legs) holds a bow that draws back on every keypress and releases with a wobble,... |
| `designs/minecraft/poc_mc_snowbiome.c` | `balanced` | Snowy Taiga Biome | Left: pine-tree silhouettes in falling, swaying snow; a drift line along the bottom accumulates in quantized steps de... |
| `designs/minecraft/poc_mc_splash.c` | `always` | Splash Screen | Left: a big 2x blocky MINE/CRAFT logo over dotted blocky terrain, twinkling stars, a hashed splash line wobbling besi... |
| `designs/minecraft/poc_mc_steve.c` | `balanced` | Steve's Stride | Left:  blocky Steve walks in place with a two-frame leg cycle and arm swing whose tempo follows wpm, plus a soft body... |
| `designs/minecraft/poc_mc_tnt.c` | `always` | TNT Fuse Chain | Left: two TNT blocks on a ground line with a fuse spark that burns down and blinks faster near the end, then a full w... |
| `designs/minecraft/poc_mc_villager.c` | `balanced` | Hmm, Trade? | Left:  a robed villager; on each keypress an emerald pops above its head with a trade arrow into a "Hmm" speech bubbl... |
| `designs/minecraft/poc_mc_wolf.c` | `balanced` | Good Wolf | Left:  side-view wolf that sits when idle and stands with a wagging tail on recent typing; once the press count tames... |
| `designs/minecraft/poc_mc_xp.c` | `balanced` | XP & Enchanting | Total key presses double as the XP level: the bright XP bar fills with presses, a LEVEL UP banner and border blink wh... |
| `designs/reactive/poc_bounce.c` | `always` | Bounce | Always-animated at ~10 fps: the firmware redraws continuously while awake |
| `designs/reactive/poc_capacitor.c` | `balanced` | Capacitor Flower | The reservoir is a stateless estimate from the press count, WPM and press age: presses add charge, while age leaks it... |
| `designs/reactive/poc_dvd.c` | `always` | DVD Screensaver | The classic bouncing DVD logo, fully deterministic from now_ms |
| `designs/reactive/poc_pendulum.c` | `always` | Pendulum Wave | Always-animated at ~10 fps while awake |
| `designs/reactive/poc_ripple.c` | `balanced` | Ripple | Typing-reactive impact rings |
| `designs/reactive/poc_ripple_rings.c` | `always` | Ripple Rings | A press is noticed by last_press_ms moving, every age is an unsigned difference, and a row drops out once its life ha... |
| `designs/reactive/poc_ripples.c` | `balanced` | Keypress Ripples | Four ring ages come from the latest press and WPM cadence, with no stored history |
| `designs/reactive/poc_speedlines.c` | `balanced` | Manga Speed Lines | Balanced mode: the radial lines pulse continuously; burst amplitude comes from press recency (last_press_ms) and the... |
| `designs/reactive/poc_thermal.c` | `balanced` | Thermal Plume | The renderer is a pure function of the state snapshot and now_ms: there is no simulation history or writable static s... |
| `designs/reactive/poc_trail.c` | `balanced` | Comet Trail | Typing-reactive comet trail |
| `designs/reactive/poc_worms.c` | `always` | Sine Worms | Always-mode screensaver: never throttles, never sleeps, it just keeps swimming |
| `designs/scenes/poc_coffee.c` | `balanced` | Coffee Break | Left is a steaming cup: cup, handle and saucer are static geometry, the two steam wisps are sine curves driven by now_ms |
| `designs/scenes/poc_coffee_break.c` | `balanced` | Coffee Break | The steam and the pulse trace run on now_ms, so the panel breathes while someone types and settles when the board goe... |
| `designs/scenes/poc_cyberpunk.c` | `always` | Cyberpunk Night Market | Every frame is derived from now_ms and the state snapshot; there is no persistent simulation state or allocation |
| `designs/scenes/poc_elevator.c` | `balanced` | Layer Elevator | The layer stack is an eight-floor elevator shaft |
| `designs/scenes/poc_focus.c` | `balanced` | Focus Mode | Do-not-disturb face |
| `designs/scenes/poc_glitch.c` | `balanced` | Glitch Deck | Cyberpunk text-UI patterns, all deterministic from now_ms |
| `designs/scenes/poc_knight.c` | `always` | Knight's Tour | A self-playing knight's tour on an 8x8 board with 8 px cells, solved with the Warnsdorff heuristic (always move to th... |
| `designs/scenes/poc_lights.c` | `always` | Holiday Lights | Every bulb and sparkle is a pure function of now_ms, so the chase restarts in step with the clock instead of accumula... |
| `designs/scenes/poc_retroterm.c` | `balanced` | CRT Terminal Boot | Motion stays modest once boot finishes: the prompt cursor blinks on a 500 ms cycle with eased edges and the right-hal... |
| `designs/scenes/poc_sfxpop.c` | `events` | Manga SFX Pop | Event-driven: the SFX word index advances with the total press count, and an impact frame pops for ~900 ms after a pr... |
| `designs/scenes/poc_typewriter.c` | `balanced` | Typewriter Terminal | Text-and-UI patterns, all deterministic from now_ms |
| `designs/scenes/poc_vnbox.c` | `balanced` | VN Dialogue Box | Visual-novel dialogue: a notched window at the bottom of the half with a name plate, typewriter text reveal and a bli... |
| `designs/seasonal/poc_birthday.c` | `balanced` | Birthday Cake | Left: a two-layer cake with dripping icing on a plate |
| `designs/seasonal/poc_diwali.c` | `balanced` | Diwali Diya Lanterns | Every frame is stateless and deterministic from now_ms plus the state snapshot |
| `designs/seasonal/poc_easter.c` | `balanced` | Easter Scene | A bunny sprite hops along a ground line (ping-pong x, parabolic hop y, both pure functions of now_ms) past three deco... |
| `designs/seasonal/poc_halloween.c` | `balanced` | Spooky Night | Every pixel is derived from now_ms and the state snapshot, so identical inputs always produce identical frames; the f... |
| `designs/seasonal/poc_heart.c` | `balanced` | Valentine Heart | No persistent state, no heap, integer math only |
| `designs/seasonal/poc_heartcurve.c` | `balanced` | Heart Curve | Parametric heart after TurtleAnimations legacy/arametric_heart.py: x = 15 sin^3 k, y = 12 cos k - 5 cos 2k - 2 cos 3k... |
| `designs/seasonal/poc_hearts.c` | `always` | Floating Hearts | Every heart is a pure function of now_ms and wpm (rise speed only), so frames are deterministic and typing just speed... |
| `designs/seasonal/poc_hearts_rise.c` | `balanced` | Rising Hearts | The hearts climb on now_ms and the monitor pulses on a rate derived from wpm, so the panel is alive while typing and... |
| `designs/seasonal/poc_patrick.c` | `balanced` | St. Patrick | Left: a shamrock — three filled-circle lobes plus a curved stem — whose size pulses on a deliberate 2 s cycle, ringed... |
| `designs/seasonal/poc_pumpkin.c` | `always` | Jack-o-Lantern | The pumpkin body is painted filled and the face carved back out; the candle flame radius follows a deterministic 100... |
| `designs/seasonal/poc_sakura.c` | `balanced` | Cherry Blossom | Hanami scene, fully deterministic from now_ms: the renderer keeps no persistent state at all, so the same (state, now... |
| `designs/seasonal/poc_spring.c` | `balanced` | Blooming Flower | The bloom stage is a pure function of the session press total (left+right presses), the drift of the falling petals a... |
| `designs/seasonal/poc_valentine.c` | `always` | Valentine | Left is one big filled heart (two lobes plus a filled triangle) whose size pulses with a heartbeat derived from now_m... |
| `designs/seasonal/poc_xmas.c` | `balanced` | Christmas | Every pixel derives from (state, now_ms); there is no persistent static state, so frames are deterministic |
| `designs/star-wars/poc_sw_astromech.c` | `events` | Astromech | The ABI has no last-press-side bit, so a tiny previous-counter tracker identifies which half advanced (or the dominan... |
| `designs/star-wars/poc_sw_cantina.c` | `balanced` | Cantina Band | Every frame is derived from the state snapshot; no simulation state is retained |
| `designs/star-wars/poc_sw_capitalship.c` | `always` | Capital Ship | Every frame is stateless and deterministic from now_ms and the state snapshot |
| `designs/star-wars/poc_sw_cockpit.c` | `events` | Cockpit Status | Every pixel is a pure function of the state snapshot; there is no retained mutation, heap, clock-driven animation, or... |
| `designs/star-wars/poc_sw_crawl.c` | `always` | Opening Crawl | Five session-report lines rise from the bottom edge and converge on a vanishing point at y=20 |
| `designs/star-wars/poc_sw_detonator.c` | `events` | Thermal Detonator | Each keypress plants a fresh original geometric disk mine |
| `designs/star-wars/poc_sw_dogfight.c` | `always` | Dogfight | Every frame is stateless and deterministic from the state snapshot; unsigned press-age subtraction is wrap-safe |
| `designs/star-wars/poc_sw_holo.c` | `balanced` | Holo Message | Everything is derived from the state snapshot and now_ms; there is no persistent state, heap, floating point, or devi... |
| `designs/star-wars/poc_sw_lightning.c` | `balanced` | Force Lightning | Every pixel is derived from now_ms and the state snapshot; no persistent mutable state, heap, floating point, or devi... |
| `designs/star-wars/poc_sw_podracer.c` | `always` | Podracer | An original geometric desert-racer homage; every frame is stateless and deterministic from now_ms and the state snapshot |
| `designs/star-wars/poc_sw_saber.c` | `balanced` | Saber Duel | Every pixel is derived from the state snapshot and now_ms; there is no persistent mutable state |
| `designs/star-wars/poc_sw_sunset.c` | `always` | Binary Sunset | The scene is an original geometric homage to the binary-sunset trope, not a reproduced character or sprite |
| `designs/star-wars/poc_sw_trench.c` | `always` | Trench Run | Everything is derived from now_ms and the state snapshot; WPM scales the approach speed and a recent key press launch... |
| `designs/star-wars/poc_sw_walkers.c` | `always` | Siege Walkers | The scene is stateless and deterministic from now_ms and WPM; all motion uses integer math and kso_sin32 phases |
| `designs/status/poc_asciiart.c` | `balanced` | ASCII Sprite Gallery | Balanced mode: the gallery performs a one-shot eased entrance whenever the layer or the press count changes, then hol... |
| `designs/status/poc_balance.c` | `balanced` | Half Balance Scale | The scale is a pure function of the state snapshot and now_ms; a small sine rock keeps the mechanism alive without st... |
| `designs/status/poc_battery.c` | `balanced` | Power & Telemetry | The kso_state_t ABI has no battery or USB fields, so battery level, charging and link state are derived deterministic... |
| `designs/status/poc_capsword.c` | `balanced` | Caps Word Train | A changed press counter or last_press_ms adds one car; repeated renders of the same event add nothing |
| `designs/status/poc_clock.c` | `balanced` | Clock | Status/telemetry clock |
| `designs/status/poc_conn.c` | `balanced` | Link Panel | The chain glyph is two interlocking rounded rects — the same arc/link weaving idiom as TurtleAnimations legacy/arc_we... |
| `designs/status/poc_constellation.c` | `balanced` | Press Constellation | Every pixel is derived from the state snapshot plus now_ms; the only retained state is the eased bridge length |
| `designs/status/poc_courier.c` | `balanced` | Cross-Half Courier | The animation clock is quantized to 100/500 ms and frozen at 60 s |
| `designs/status/poc_encoder.c` | `balanced` | Encoder Dial | Detent ticks and the radial needle follow the spoke / orbit pattern of TurtleAnimations legacy/starburst_orbit.py, qu... |
| `designs/status/poc_filmstrip.c` | `balanced` | Layer Name Filmstrip | A long layer name pauses for 900 ms after a layer/name change, then scrolls only when it exceeds its window |
| `designs/status/poc_flipclock.c` | `balanced` | Split-Flap Counter | Solari-board telemetry: every value lives on a split-flap card — rounded frame, hinge seam across the middle, 2x-scal... |
| `designs/status/poc_goalring.c` | `balanced` | Daily Goal Ring | The ring is built from 64 arc slots sampled off the 32-step sine table, so the ring needs no angle arithmetic; the fi... |
| `designs/status/poc_heatgrid.c` | `balanced` | Press Heat Grid | Every cell owns a fixed hash byte and darkens as the session press total passes that value, which gives a per-cell he... |
| `designs/status/poc_keyecho.c` | `balanced` | Key Echo Stack | A bounded static ring remembers the last ECHO_MAX keys: every new press drops a tile that hangs for 100 ms (anticipat... |
| `designs/status/poc_keymap.c` | `balanced` | Keymap Schematic | Both halves draw the schematic of THAT half of the split keyboard: a 6x5 grid of 9x9 rounded key cells with 2 px gaps... |
| `designs/status/poc_keystats.c` | `balanced` | Stat Sheet | Balanced mode: the sheet performs one-shot eased beats on counter, lock, layer and key changes, then holds still |
| `designs/status/poc_layer_window.c` | `balanced` | Layer Window | Four rows are a sliding window over an eight-layer stack; the window follows the active layer but always shows four r... |
| `designs/status/poc_layerstack.c` | `balanced` | Layer Stack | Balanced mode: the stack performs one-shot eased beats on layer, key and counter changes, then holds still |
| `designs/status/poc_layout.c` | `balanced` | Layout | The legend takes the one-glyph-per-key idea from TurtleAnimations interactive/keyboard_fireworks.py and fixes it into... |
| `designs/status/poc_mod_grid.c` | `balanced` | Mod Grid | Balanced mode: the grid performs one-shot eased beats on modifier, lock, WPM and key changes, then holds still |
| `designs/status/poc_modchord.c` | `balanced` | Modifier Chord Constellation | Active modifiers make filled nodes and solid traces; inactive modifiers stay dotted |
| `designs/status/poc_modmatrix.c` | `balanced` | Modifier Matrix | Balanced mode: the matrix performs one-shot eased beats on modifier, lock and count changes, then holds still |
| `designs/status/poc_packets.c` | `balanced` | Split Link Packets | Every frame is derived from the state snapshot and now_ms; the only retained state is the recency-bar and pill transi... |
| `designs/status/poc_session_clock.c` | `balanced` | Session Clock | Session time is now_ms from power-on, minutes wrap at 100, and every age is an unsigned difference |
| `designs/status/poc_sparkline.c` | `balanced` | WPM Sparkline | One WPM sample is pushed into a 30-slot ring buffer per full second of now_ms, so the trace is a 30 s window that scr... |
| `designs/status/poc_status.c` | `balanced` | Status Minimal | Balanced mode: the panel performs one-shot eased beats on presses and status changes, then holds still |
| `designs/status/poc_strata.c` | `balanced` | Typing Strata | The press total addresses a bounded core window |
| `designs/status/poc_ticker.c` | `balanced` | News Ticker | The left half pins a fixed WPM band on top and scrolls two status marquees whose text is formatted into one bounded s... |
| `designs/status/poc_uptime.c` | `balanced` | Session Clock | Balanced-cadence session instrument: the clock ticks continuously, so the panel redraws a few times per second |
| `designs/warhammer-40k/poc_wh_altar.c` | `balanced` | Skull Altar | Every pixel is derived from the state snapshot; there is no persistent simulation state |
| `designs/warhammer-40k/poc_wh_aquila.c` | `events` | Imperial Aquila | A press within 1.2 s at 8+ WPM raises the wings for that frame; a later redraw returns them to rest |
| `designs/warhammer-40k/poc_wh_bolter.c` | `events` | Bolter | Shot age comes from last_press_ms/now_ms; the eight-round magazine and its timed refill come from the press counters |
| `designs/warhammer-40k/poc_wh_cathedral.c` | `balanced` | Gothic Cathedral | The clock is quantized here as well as by the caller; every pixel is otherwise derived from the state snapshot |
| `designs/warhammer-40k/poc_wh_chainsword.c` | `balanced` | Chainsword | All motion is derived from now_ms, WPM and last_press_ms; no simulation state is retained |
| `designs/warhammer-40k/poc_wh_chaos.c` | `always` | Chaos Vortex | All artwork is original procedural geometry; no franchise sprites, logos, or character designs |
| `designs/warhammer-40k/poc_wh_droppod.c` | `events` | Drop Pod | A small counter-edge latch detects three presses inside a two-second burst window |
| `designs/warhammer-40k/poc_wh_necron.c` | `balanced` | Necron Pylon | All motion and energy are derived from the state snapshot; there is no retained simulation state |
| `designs/warhammer-40k/poc_wh_orbital.c` | `always` | Orbital Bombardment | Three deterministic kinetic-strike cycles share one clock; typing shortens their period without moving the layout |
| `designs/warhammer-40k/poc_wh_plasma.c` | `balanced` | Plasma Charge | Every pixel is deterministic from the state snapshot and now_ms; no charge or particle history is stored |
| `designs/warhammer-40k/poc_wh_seals.c` | `events` | Purity Seals | Event-driven Imperial proclamation: redraws only on key/status changes |
| `designs/warhammer-40k/poc_wh_skull.c` | `balanced` | Servo Skull | Everything is derived from the state snapshot |
| `designs/warhammer-40k/poc_wh_titan.c` | `always` | Titan Walker | Every pose is derived from the state snapshot; a 30 s crossing, an 8 s gait, and sine-driven light and reactor pulses... |
| `designs/warhammer-40k/poc_wh_tyranid.c` | `always` | Tyranid Swarm | Every pose is derived from the state snapshot, so the swarm needs no retained simulation or mutable static data |
| `designs/weather/poc_autumn.c` | `balanced` | Autumn | Leaf fall speed and gust strength scale with wpm; the leaf pile on the right grows with total keypresses |
| `designs/weather/poc_clouds.c` | `balanced` | Cloudy Sky | Day sky: a breathing sun and five cumulus blobs (overlapping circles) drifting at different signed speeds, plus birds |
| `designs/weather/poc_fog.c` | `balanced` | Fog Bank | Drifting fog over a moonlit horizon: five horizontal dithered bands scroll at different signed speeds; 8x8 hash cells... |
| `designs/weather/poc_glyphrain.c` | `always` | Glyph Rain | Matrix-style glyph rain, always on |
| `designs/weather/poc_rain.c` | `balanced` | Rain shower + digital rain | Ambient weather scene, fully deterministic from now_ms |
| `designs/weather/poc_rain_umbrella.c` | `balanced` | Umbrella Rain | The canopy is a parabola sampled in integer steps, its five ribs land on that same arc, and every drop is a short sla... |
| `designs/weather/poc_snow.c` | `balanced` | Snowfall | Gentle snowfall, deterministic from now_ms |
| `designs/weather/poc_storm.c` | `balanced` | Lightning storm + drizzle on glass | Fully deterministic from now_ms |
| `designs/weather/poc_storm_flash.c` | `balanced` | Lightning Flash | A flash fires on a 3600 ms cycle, choreographed in 100 ms frames: a 200 ms charge (anticipation) at the end of the ol... |
| `designs/weather/poc_weather.c` | `balanced` | Weather Icon Forecast | A cycling weather glyph with a big temperature on one half and a 4-slot forecast strip on the other |
| `designs/weather/poc_wind.c` | `always` | Wind | Streak speed and the gust envelope follow wpm + typing recency, so the air calms down when typing stops |

316 designs — 12 `events`, 170 `balanced`, 134 `always`.

<!-- END GENERATED INDEX -->
