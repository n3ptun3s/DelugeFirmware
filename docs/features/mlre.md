# mlre mode

A live-sampling cut/loop mode after monome's mlr and sonocircuit's mlre for norns: six tape tracks, each a mono
16-second buffer you record into live, then cut, loop, reverse and re-pitch from the grid.

Enable it under *Community Features → MLRE Mode* (on by default). Open it from song view with **shift + keyboard**;
leave with **back** or **keyboard**. Play, record, tempo and shift keep their normal behaviour while it's open.

## Grid

| Row | Content |
| --- | --- |
| top | patterns 1-4 · recalls 1-4 · … · page CUT (col 15) · page SPEED (col 16) |
| 2-7 | tracks 1-6 |
| bottom | track select 1-6 |
| sidebar, left column | rec / overdub per track — shift + press clears the track and frees its memory |
| sidebar, right column | play / stop per track |

**CUT page:** press a pad to jump there. Hold one pad and press another in the same row to loop that range;
a single press resets the loop to the whole track.

**SPEED page:** column 1 toggles reverse, columns 5-11 pick the octave from -3 to +3 (column 8 is 1×).

## Recording

On an empty track, rec starts a fresh recording. With the clock running it waits for the next bar and records
*Rec length* bars (1/2/4/8), then loops automatically. Without the clock it records until you press rec again
(16 s max). On a track that already has audio, rec toggles overdub; *Feedback* sets how much of the old audio
survives each pass.

The record source is the codec input (L+R, L or R) or *Resample*: the song's own output, before mlre is mixed in.

## Patterns and recalls

Press an empty pattern pad to arm it — recording starts with the next cut, loop, speed, reverse or play/stop
event and ends when you press the pad again. It then loops; press to stop / restart, shift + press to clear.
With the clock running, the pattern length is rounded to the quantise grid.

A recall pad stores the loop, step, speed, direction and play state of all tracks on first press and restores
them on later presses; shift + press clears it.

## Controls

| Control | Function |
| --- | --- |
| select encoder | edit the current parameter; press to step through Feedback, Rec length, Level, Pan, Lowpass, Input, Quantise |
| gold knob 1 / 2 | level / lowpass of the selected track |
| horizontal encoder | rec length |
| vertical encoder | select track |

*Quantise* (off, 1/16, 1/8, 1/4, bar) applies to cuts, loops and speed changes while the clock runs. A press
up to 1/8 of a grid step late still counts for that step, and the head lands where it would have been.

## Limits

- Buffers are not saved with the song yet — they live until you clear the track or power off.
- Recording at speeds other than 1× writes once per buffer cell, so it's coarse rather than resampled.
- No sample loading from the card yet; record from the input or resample the song.
