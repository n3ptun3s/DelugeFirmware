# Audio scrub

mlr-style playhead cuts and loops on the song's clips. Nothing is buffered: audio clips keep streaming from the card
as usual and synth, kit, MIDI and CV clips keep playing their notes, so it works with as many clips as the song can
play. Record and edit clips the usual way; scrubbing only moves where they play from. Turn it on or off under
*Community Features → Audio Scrub*.

## In song view (rows layout)

On a clip that is playing:

| Gesture | Function |
| --- | --- |
| shift + pad | cut: the clip jumps to the part under that pad and plays on from there |
| shift + double tap a pad | loop that pad |
| shift + hold a pad + press another in the same row | loop the range between the two pads; pads outside it dim |
| … pressing the right pad first | audio clips: the range plays backwards (the sample is reversed) |
| … pressing the left pad first | audio clips: forwards again |
| shift + single pad | leave the loop (direction stays) |
| stop / relaunch the clip | back in step with the song, loop gone |

The pad columns follow the song view zoom, so zooming in gives finer cut points. On a reversed audio clip the
columns still mean the same bit of the sample. Instrument clips stop their sounding notes on a cut; with
*Catch Notes* on, notes the new position lands inside of start late. Everything else works as before: tapping a
clip opens it, shift + hold + select encoder recolours it, hold + another row clones it, and the sidebar launches
and mutes. Only shift + short tap no longer opens a *playing* clip (a plain tap still does).

## Scrub view

Shift + keyboard in song view opens a dedicated grid for the song's clips.

| Area | Function |
| --- | --- |
| rows 6–1 | one clip each, top to bottom as in song view; vertical encoder scrolls through more |
| CUT page | 16 cut positions over the whole clip; double tap one to loop it, hold one and press another to loop that range (right one first = backwards for audio), press one alone to leave the loop |
| SPEED page | audio clips only: col 0 reverse, cols 4–10 transpose −3…+3 octaves (time-stretched, stays in sync) |
| top row, cols 0–7 | eight sequences of recorded cuts, see below |
| bottom row | the 16 performance FX, one pad each at a fixed strength: momentary, a long press latches, a press on a latched pad releases it. Stutter is momentary only |
| sidebar left | resync: drop the loop and random, play forwards again and put the clip back in step with the song. The white pad at the bottom does this for all clips |
| sidebar right | launch / stop the clip (song launch quantisation applies; with shift, instantly). The top pad shows the master output level |
| select encoder | quantise for cuts and loops: off, 1/16, 1/8, 1/4, bar — also used by the song view gestures. Press it to set the sequence length instead (bars or free) |
| keyboard | swap the pads for the whole performance FX grid (16 FX, 8 strengths each), played the same way as the bottom row. Press it again to get the clips back; the sidebar stays. Back leaves the view |
| scale, cross screen | swap the display's menu pages |
| shift + a clip's row | the gold encoders show and change that clip (no cut); the same again goes back to the song. The display marks the clip with * |

The display shows the clip last pressed. A press up to 1/8 of a grid step late still counts for that step, and the
playhead lands where it would have been. Cuts move the clip's playhead for good, as in mlr: the clip carries on from
there, also after leaving the view.

## Random

Page 2 of the menu sets the random mode of the clip last pressed. At each step (1/16 of the clip) it jumps to a random
step with the set chance, inside the clip's loop or otherwise anywhere in the clip. Select press swaps between *MODE*
and *CHANCE*, turning changes the value. The setting is saved with the song. Resync turns it off.

## Sequences

The top row records cuts as control events, like mlr's pattern recorders. No audio is recorded, so a sequence takes
next to no memory. Events run on song time rather than clip time, because a cut moves the clip's own position.

| Pad | Press |
| --- | --- |
| empty (faint) | arm: blinks red, the next cut starts recording |
| recording (red) | end recording, the sequence plays straight on |
| playing (green) | release to stop; cut while holding it to add to it |
| stopped (dim green) | start again from the next quantise line |
| any, held + save | delete the sequence |

Cuts, loops, resyncs and the reverse and octave pads of the SPEED page are recorded, across all clips. With length *BARS* a sequence is rounded
to whole bars. With *FREE* it ends where you end it, on the quantise grid, or exactly there with quantise off.
Sequences keep playing after leaving the view, are saved with the song, and start over when playback restarts. A
resync doesn't stop a playing sequence: its next cut moves the clip again.

## Limits

- Reverse and transpose change the audio clip's own settings and are saved with the song. Cuts and loops are not.
- Instrument clips can't be reversed by pad order; they always loop forwards.
- No varispeed: transpose time-stretches.
- A cut into a part of a long clip that is no longer cached can be silent briefly while it loads from the card.
- Clips set to play in reverse or ping-pong direction ignore cuts and loops.
- The grid session layout has no time axis, so the song view gestures only work in the rows layout.
- Only cuts made in the scrub view are recorded, and sequences only play in song mode, not in the arranger.
- Random settings aren't recorded. A clip holds up to 512 recorded events.
- Resync doesn't reset transpose.
- Firmware without this feature ignores sequences, and they are lost if the song is saved there.
