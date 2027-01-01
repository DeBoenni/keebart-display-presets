The Mistral Vibe "M" mark bounces around the left display; the right display shows typing statistics.

Keyboard state     |  On screen
-------------------------------------------------------------------------
Idle animation     |  Left: M mark bounces DVD-screensaver style, flips
                   |  outline/inverted on every wall hit, corner hits counted (C)
Typing             |  Right: WPM number and the one-second history graph update
Layer              |  Left footer: layer name (BASE when empty)
Key counts         |  Right: L/R press counters
Modifiers          |  Right: MODS row lights C S A G (Ctrl Shift Alt GUI)
Locks              |  Right: [CAPS] [CW] [NUM] [SCR]

The mark is drawn from the Mistral 5x5 pixel grid at 8 px per cell (40x40 px).
Motion is a pure function of `now_ms`: integer triangle waves, wall hits every
1000/2200 ms, pattern repeats every 22000 ms. Blank after 59 s idle.

Mistral and the Mistral logo are trademarks of Mistral AI; the mark is used
here as a fan-made keyboard decoration, not affiliated with or endorsed by
Mistral AI.
