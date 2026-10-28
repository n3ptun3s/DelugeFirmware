# Audio scrub

mlr-style playhead cuts and loops on audio clips. Nothing is buffered: the clips keep streaming from the card as
usual, so it works with as many audio clips as the song can play. Record and edit clips the usual way; scrubbing
only moves where they play from. Turn it on or off under *Community Features → Audio Scrub*.

## In song view (rows layout)

On an audio clip that is playing:

| Gesture | Function |
| --- | --- |
| shift + pad | cut: the clip jumps to the part of the waveform under that pad and plays on from there |
| shift + hold a pad + press another in the same row | loop the range between the two pads; pads outside it dim |
| shift + single pad | leave the loop |
| stop / relaunch the clip | back in step with the song, loop gone |

The pad columns follow the song view zoom, so zooming in gives finer cut points. Everything else works as before:
tapping a clip opens it, shift + hold + select encoder recolours it, hold + another row clones it, and the sidebar
launches and mutes. Synth, kit, MIDI and stopped clips ignore the scrub gestures. Only shift + short tap no longer
opens a *playing* audio clip (a plain tap still does).

## Scrub view

Shift + keyboard in song view opens a dedicated grid for the song's audio clips.

| Area | Function |
| --- | --- |
| rows 6–1 | one audio clip each, top to bottom as in song view; vertical encoder scrolls through more |
| CUT page | 16 cut positions over the whole clip; hold one and press another to loop that range, press one alone to leave the loop |
| SPEED page | col 0 reverse, cols 4–10 transpose −3…+3 octaves (time-stretched, stays in sync) |
| row 0 | select which clip the display shows |
| sidebar left | resync: drop the loop and put the clip back in step with the song |
| sidebar right | launch / stop the clip (song launch quantisation applies) |
| select encoder | quantise for cuts and loops: off, 1/16, 1/8, 1/4, bar — also used by the song view gestures |

A press up to 1/8 of a grid step late still counts for that step, and the playhead lands where it would have been.
Cuts move the clip's playhead for good, as in mlr: the clip carries on from there, also after leaving the view.

## Limits

- Reverse and transpose change the clip's own settings and are saved with the song. Cuts and loops are not.
- No varispeed: transpose time-stretches.
- A cut into a part of a long clip that is no longer cached can be silent briefly while it loads from the card.
- Clips set to play in reverse or ping-pong direction ignore cuts and loops.
- The grid session layout has no time axis, so the song view gestures only work in the rows layout.
