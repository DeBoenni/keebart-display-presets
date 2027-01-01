# Motion-Language Spec for Keebart OLED PoC Designs

Adapted from `motion-skills:animation-principles` and `motion-skills:motion-art-direction`
for the constraints of a 64x128 1-bit monochrome OLED at ≤10 fps, integer-only math.

## Hardware Constraints (from AGENTS.md + sdk/)

- **Display**: 64x128 portrait, 1-bit monochrome (SSD1312 page layout)
- **Math**: Integer-only. `kso_sin32(phase)` gives a 32-step sine table in [-127, 127].
- **Memory**: ≤2 KiB static writable data, ≤1 KiB stack per render path. No heap.
- **Frame rate**: ≤10 fps (100 ms per frame minimum). All durations quantized to 100 ms.
- **Determinism**: Animation must be procedural in `now_ms` — no baked frame sequences.
- **Animation modes**: `events` (redraw on change), `balanced` (~10fps active, 2fps idle),
  `always` (10fps while awake). First line of file: `// Animation: events|balanced|always`

## Motion Personality: "Premium Minimal"

Calm-soft on the tone matrix. The display is tiny and monochrome — motion should feel
elegant and deliberate, not busy or toy-like.

| Property | Value | Rationale |
|---|---|---|
| Easing family | Decelerate (ease-out) for ~90% of moves | Eye forgives slow start less than slow end |
| Base timing unit | 100 ms (1 frame at 10fps) | Hardware quantum; build all durations as multiples |
| Transition family | Crossfade via dither density + position ease | No wipes/spins on 1-bit; use Bayer dither for fades |
| Stagger rhythm | 100 ms (1 frame) per item, cap 500 ms total | At 10fps, sub-frame stagger is invisible |
| Motion intensity | Travel ≤ 32px per move, scale steps of 1px, overshoot ≤ 1px | Tiny screen; large moves read as teleporting |
| Hold discipline | ≥ 200 ms (2 frames) of stillness after each beat | Lets the eye rest on a 64x128 canvas |

## Easing on Integer-Only Hardware

Use `kso_sin32` creatively for easing curves. The 32-step table maps phase 0-31 to [-127,127].

### Ease-Out (decelerate into rest) — for enters, landings
```c
// t in [0, 256] maps to eased value [0, 256] — fast start, gentle settle
static int ease_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 8) / 256;  // map t to phase 0..8 (first quarter sine)
    return (kso_sin32((uint32_t)phase) * 256) / 127;
}
```

### Ease-In (accelerate away) — for exits
```c
static int ease_in(int t) {
    return 256 - ease_out(256 - t);
}
```

### Ease-In-Out (symmetric) — for moves/repositions
```c
static int ease_in_out(int t) {
    if (t <= 0) return 0;
    if (t >= 256) return 256;
    int phase = (t * 16) / 256;  // half sine period: 0->127->0
    int s = kso_sin32((uint32_t)phase);
    return (s * 128) / 127 + 128;  // map [-127,127] to [0,256]
}
```

### Linear — ONLY for continuous loops (spinners, marquees, ambient drift)

### Fixed-point position interpolation
```c
// Move from (x0,y0) to (x1,y1) over duration_ms with easing
// progress = elapsed_ms * 256 / duration_ms  (0..256)
// eased = ease_out(progress)  (0..256)
// x = x0 + (x1 - x0) * eased / 256
```

## Timing Scale (quantized to 100ms frames)

| Element | Frames | Duration | Example |
|---|---|---|---|
| Micro-interaction (keypress blip, toggle) | 1-2 | 100-200ms | Modifier chip flash |
| UI transition (panel slide, text change) | 2-4 | 200-400ms | Layer name change |
| Hero move (main animation event) | 4-8 | 400-800ms | Rocket launch, burst |
| Ambient loop (background drift) | continuous | varies | Starfield twinkle |

Distance scaling: add ~1 frame (100ms) per 16px of travel distance.

## Stagger (at 10fps, 1 frame = 100ms)

- Lists/grids: stagger by **1 frame (100ms)** per item
- Cap total reveal at **5 frames (500ms)** — if more items, reduce to every-other-frame
- Stagger direction: top-to-bottom, or radiating from focal point
- Example: 5 menu items appear at t=0, 100, 200, 300, 400ms

## Anticipation & Follow-Through (1-frame granularity)

- **Anticipation**: 1 frame (100ms) counter-move before main action
  - Example: ball dips 1px down before bouncing up
  - Example: rocket shrinks 1 frame before launching
- **Follow-through**: trailing elements settle 1 frame (100ms) after the hero stops
  - Example: explosion particles continue 1 frame after the flash core fades
  - Example: text label appears 1 frame after the icon lands

## Arcs

Natural movement curves. Instead of straight-line translation:
- Add a perpendicular sine offset: `x = lerp(x0,x1,t) + kso_sin32(t*8) * arc_height / 127`
- Bouncing balls follow parabolic arcs (gravity), not triangle waves
- Orbiting elements follow circular paths via sin/cos from kso_sin32

## Three Motion Layers (Hero / Support / Texture)

Every design must identify and separate these layers:

| Layer | What | Motion budget |
|---|---|---|
| **Hero** | The one thing the design is about | Boldest move, longest ease, lands on a beat |
| **Support** | Context that helps the hero | Smaller, faster, ease-out, never competes |
| **Texture** | Background ambient life | Subliminal: slow loops, low contrast, dithered |

**Rule**: Exactly ONE hero per frame. If two elements compete for the eye, demote one.

## Restraint — What NOT to Animate

- Don't animate the entire 64x128 frame at once — hold an anchor so the eye has a home
- Don't stack transitions (no slide AND fade AND spin simultaneously)
- Don't loop-animate text the viewer is reading (marquee is OK for status, not for labels)
- Don't add overshoot to status/telemetry data — it reads as toy-like
- One "wow" moment per design. A second one cancels the first.

## Bayer Dithering for 1-Bit Fades

Since the display is 1-bit, "opacity" is simulated with ordered dithering.
A 4x4 Bayer matrix threshold determines whether a pixel lights up:

```c
static const uint8_t BAYER4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};
// To draw at "opacity" level (0-16): pixel is on if BAYER4[(y&3)*4+(x&3)] < opacity
```

Use this for: fade-in/out transitions, ghost trails, ambient texture density.

## Consistency Check (per design)

Before marking a design done, verify:
- [ ] Same easing family on comparable moves (no stray linear on enters)
- [ ] All durations are multiples of 100ms
- [ ] Stagger rhythm consistent across grouped reveals
- [ ] Hold discipline: ≥200ms rest between major moves
- [ ] Exactly one hero per frame
- [ ] Three motion layers identified (hero/support/texture)
- [ ] Compiles clean with `-std=c11 -O2 -Wall -Wextra -Werror -Wpedantic`
- [ ] Passes `check.sh` (ink coverage, motion detection, memory budgets)

## Design Pattern: Before & After

### Before (linear, robotic):
```c
// Ball moves at constant speed — reads as mechanical
int x = (int)((now_ms / 10u) % 64u);
```

### After (eased, organic):
```c
// Ball eases into each bounce — reads as physical
uint32_t cycle = now_ms % 2000u;
int progress = (int)(cycle * 256u / 2000u);  // 0..256
int eased = ease_out(progress);               // decelerating
int x = start_x + (end_x - start_x) * eased / 256;
```
