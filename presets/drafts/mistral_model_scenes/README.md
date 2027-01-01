Ten Mistral brand-kit scenes animate on the left display; the right display shows spring-eased typing statistics.

Keyboard state     |  On screen
-------------------------------------------------------------------------
Idle animation     |  Left: scenes auto-rotate every 30 s (MISTRAL ->
                   |  DEVSTRAL -> CODESTRAL -> PIXTRAL -> MINISTRAL ->
                   |  MAGISTRAL -> LARGE 3 -> MEDIUM 3 -> VOXTRAL ->
                   |  TIMESTRAL)
Ctrl+Alt + any key |  Left: advance to the next scene (next render, <=100 ms)
                   |  and restart the 30 s auto-rotate timer
Typing             |  Right: WPM number (spring-eased, overshoots and
                   |  settles), 12-bar history graph, bouncing WPM ball
Layer              |  Left footer + right marquee: layer name (BASE when empty)
Key counts         |  Right: L/R press counters (bounce on change), TOT line
Modifiers          |  Right: MODS row lights C S A G (Ctrl Shift Alt GUI)
Locks              |  Right: CAPS / NUM / SCR / CW tags (invert + bounce)
Last key           |  Right: KEY pop box with blinking cursor

The scenes (left display):
- MISTRAL: the official pixel-cat emblem (exact 7x5 grid from the Mistral
  brand, 3 px per cell) chases a pulsing yarn ball with a 6-frame lag and
  pounces on a 24-frame cycle (crouch, leap with overshoot, landing squash).
- DEVSTRAL: the code-window icon hops across the arena; the screen shows the
  emblem, a growing code line and a blinking cursor; the title-bar activity
  dot pulses.
- CODESTRAL: the retro-computer icon does a happy hop every 1.6 s with a
  landing squash; the screen emblem invert-flashes every 4 s and the
  keyboard keys light in a typing wave.
- PIXTRAL: the camera icon bounces DVD-screensaver style, squashes and flips
  inverted on wall hits, shutter-blinks every 4.7 s.
- MINISTRAL: the flame-creature icon jumps on a 1.6 s cycle with a landing
  squash, a flickering tip and a blink every ~4 s.
- MAGISTRAL: the reading cat sits on the lower shelf between the book
  spines; the middle book slides up and back every 4.8 s, the cat blinks
  every ~5 s and its tail flicks.
- LARGE 3: the mountain icon with the emblem M cut out at the peak; a
  cloud drifts across the sky (30 s crossing) and snowflakes fall from
  the cloud band onto the slopes.
- MEDIUM 3: the bird icon bobs on its branch and flicks its tail while a
  dark shimmer gap sweeps across the rainbow strip.
- VOXTRAL: the microphone icon bobs gently while sound-wave bars pulse
  outward on both sides of the capsule (a dark gap travels out).
- TIMESTRAL: the hourglass icon drains sand from the top bulb to the
  bottom over 20 s, then plays a 200 ms squash accent (the flip) and
  starts over; a stream pixel runs at the waist while draining.

Scene changes play a 300 ms top-down wipe. All motion is procedural in
`now_ms` (no baked frame sequences; the right-display springs and the scene
switch state are the only cross-frame state), quantized to 100 ms frames
(<=10 fps), integer-only, no heap; static writable data stays far below the
2 KiB budget. Blank after 59 s idle. Scene drawing is clipped to the arena
frame; the Devstral window slides in from behind the left frame edge.

The keyboard cannot know which model the vibe CLI is running (the preset
ABI carries keyboard state only), so scenes rotate on a timer and switch
manually with Ctrl+Alt+key instead of following the active model.

Sprites are 1-bit interpretations of the official Mistral brand assets
(mistral.ai/brand): the emblem is the exact 7x5 pixel-cat grid; the model
icons are traced from the official model illustrations.

Mistral and the Mistral logo are trademarks of Mistral AI; the marks are
used here as a fan-made keyboard decoration, not affiliated with or endorsed
by Mistral AI.
