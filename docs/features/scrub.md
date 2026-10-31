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
| SPEED page | audio clips only: col 0 reverse, cols 2–12 transpose by −24, −12, −7, −5, −3, 0, +3, +5, +7, +12, +24 semitones (time-stretched, stays in sync) |
| top row, cols 0–7 | eight sequences of recorded cuts, see below |
| bottom row | cols 0–7 FX macros, cols 8–15 drop builder, see below |
| sidebar left | resync: drop the loop and random, play forwards again and put the clip back in step with the song. The white pad at the bottom does this for all clips |
| sidebar right | launch / stop the clip (song launch quantisation applies; with shift, instantly). The top pad of each side shows the master output level, left and right |
| select encoder | quantise for cuts and loops: off, 1/16, 1/8, 1/4, bar — also used by the song view gestures. Press it to set the sequence length instead (bars or free) |
| keyboard | swap the pads for the whole performance FX grid on the song (16 FX, 8 strengths each): momentary, a long press latches, a press on a latched pad releases it. Press it again to get the clips back; the sidebar stays. Back leaves the view |
| scale, cross screen | cycle the display's menu pages: quantise and sequence length, random, FX target |
| shift + a clip's row | the gold encoders show and change that clip (no cut); the same again goes back to the song. The display marks the clip with * |

The display shows the clip last pressed. A press up to 1/8 of a grid step late still counts for that step, and the
playhead lands where it would have been. Cuts move the clip's playhead for good, as in mlr: the clip carries on from
there, also after leaving the view.

## FX macros

Each pad of the bottom row's left half is heard by itself, as it sets everything the effect needs, and puts it all back
afterwards. A press is momentary, a long press latches, and a press on a latched pad releases it. Leaving the view
ends latched macros too.

| Col | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Macro | low-pass | high-pass | dub delay | reverb | bitcrush | sample rate reduction | flanger | phaser |

Page 3 of the menu sets the target: *MASTER*, or all the song's *AUDIO*, *SYNTH* or *KIT* clips. Turning the select
encoder ends any latched macro, as those belong to the old target. MIDI and CV clips have no audio FX.

## Drop builder

The bottom row's right half works while held. Beat repeat is a scrub loop measured in time, so it needs no buffer and
works on every kind of clip, MIDI included. With a clip picked by shift + its row, only that clip is affected, except
by stutter, which is always on the master. Letting go lands all clips back in step with the song, which ran on
underneath.

| Col | Function |
| --- | --- |
| 8–11 | beat repeat at 1/4, 1/8, 1/16, 1/32: keeps repeating the slice it grabbed. Holding another pad changes the rate at its next line |
| 12 | auto build: from the next quarter, 4 × 1/4, 4 × 1/8, 4 × 1/16, 8 × 1/32 on the same slice, then the drop, right on time, even if still held. Letting go earlier drops at once |
| 13 | random all: every step jumps somewhere random. A clip's own random setting stays as it was |
| 14, 15 | stutter on the master, at two rates |

Recorded sequences pause for clips held by beat repeat or random all. Reverse stays as it was on the drop.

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

Cuts, loops, resyncs and the reverse and interval pads of the SPEED page are recorded, across all clips. With length
*BARS* a sequence is rounded to whole bars. With *FREE* it ends where you end it, on the quantise grid, or exactly there with quantise off.
Sequences keep playing after leaving the view, are saved with the song, and start over when playback restarts. A
resync doesn't stop a playing sequence: its next cut moves the clip again. Deleting the last playing sequence of a clip
resyncs that clip.

## Limits

- Reverse and transpose change the audio clip's own settings and are saved with the song. Cuts and loops are not.
- Instrument clips can't be reversed by pad order; they always loop forwards.
- No varispeed: transpose time-stretches.
- A cut into a part of a long clip that is no longer cached can be silent briefly while it loads from the card.
- Clips set to play in reverse or ping-pong direction ignore cuts and loops.
- The grid session layout has no time axis, so the song view gestures only work in the rows layout.
- Only cuts made in the scrub view are recorded, and sequences only play in song mode, not in the arranger.
- Random settings, FX macros and the drop builder aren't recorded. A clip holds up to 512 recorded events.
- A macro's param with automation on the clip goes back to following it at the automation's next node.
- Short beat repeats on several audio clips seek the card constantly, and may click or cost voices.
- Resync doesn't reset transpose.
- Firmware without this feature ignores sequences, and they are lost if the song is saved there.
