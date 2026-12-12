# Audio scrub

mlr-style playhead cuts and loops on the song's clips. Nothing is buffered: audio clips keep streaming from the card
as usual and synth, kit, MIDI and CV clips keep playing their notes, so it works with as many clips as the song can
play. Record and edit clips the usual way; scrubbing only moves where they play from. Turn it on or off under
*Community Features → Audio Scrub*.

## Quick start

With playback running, from song view:

1. **Shift + keyboard** opens the scrub view.
2. **Top row, pad 9** records a loop from the input, as many bars as page 12 says. It blinks until the next bar,
   records, then plays on as a loop.
3. **Shift + a pad in its row** — or just a pad, in this view — jumps the loop to that point. Double tap one to loop
   it, hold one and press another to loop the range.
4. **Bottom row, pads 8–11** are beat repeat while held, **pad 13** sends every clip somewhere random, and the
   **top row's pad 13** sends them all to the same place together.
5. **Song** or **back** leaves again. Everything keeps playing.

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
| rows 6–1 | one clip each, top to bottom as in song view. The vertical encoder steps through all clips, round from the last to the first, scrolling along. The clip it lands on is the one the menu pages and the gold encoders are about: its name pops up and its resync pad lights white |
| CUT page | 16 cut positions over the whole clip; double tap one to loop it, hold one and press another to loop that range (right one first = backwards for audio), press one alone to leave the loop |
| SPEED page | col 0 reverse (audio clips), cols 2–12 transpose by −24, −12, −7, −5, −3, 0, +3, +5, +7, +12, +24 semitones, see below. The playheads run over these pads as white squares, as on the CUT page |
| top row, cols 0–7 | eight sequences of recorded cuts, see below |
| top row, col 8 | resample the master to a loop, as many bars as the LENGTH page says. With shift, the other tracks stop instead of being soloed over, see below |
| top row, col 9 | record a loop from the input into a new audio clip, same length, see below |
| top row, col 10 | makes a new clip, of the type song view would make |
| top row, col 13 | shuffle: every playing clip jumps to the same place at each step, see below |
| the empty row under the lowest clip | makes a new clip there, when the song is short enough for one to be in view |
| bottom row | cols 0–7 FX macros, cols 8–15 drop builder, see below |
| sidebar left | resync: drop the loop and random, play forwards again and put the clip back in step with the song. The white pad at the bottom does this for all clips |
| sidebar right | launch / stop the clip (song launch quantisation applies; with shift, instantly). The top pad of each side shows the master output level, left and right. The bottom pad is the trance gate, see below |
| select encoder | quantise for cuts and loops: off, 1/16, 1/8, 1/4, bar — also used by the song view gestures, or whichever setting the page has picked |
| save + hold a clip's row | deletes that clip, or stops a recording that is still running |
| MIDI notes | sixteen notes from a learned one cut the cells of the chosen track, see below |
| song | leaves the view, so that back keeps its usual meaning underneath |
| keyboard | swap the pads for the whole performance FX grid on the song (16 FX, 8 strengths each): momentary, a long press latches, a press on a latched pad releases it. Press it again to get the clips back; the sidebar stays. Back leaves the view |
| scale, cross screen | turn the display's menu pages back and forward: quantise and sequence length, random, FX target, trance gate, auto fill, FX values, LFO, more random, dice, dub delay sync, beat repeat rates, lengths |
| synth, kit, MIDI, CV | pick the setting in that column of the menu page, left to right; their LEDs show which |
| vertical encoder | picks a track; every other pad of its row on the CUT page takes some white so the row stands out, which *Community Features → Scrub Row Marker* turns off |
| shift + a clip's row | puts the clip in the drop lane (and picks it, gold encoders included) or takes it out again. While any clip of the lane plays, beat repeat, auto and random all act on the lane alone, otherwise on every playing clip. Clips in the lane have a cyan resync pad and a * on the display. The lane lasts until the song is loaded again, not saved |
| vertical encoder press | the gold encoders go to the master; the menu pages stay with the track |
| shift + vertical encoder press | empties the drop lane |

Shift + tap tempo switches the metronome, tap tempo and the fill button work as usual.

The display shows the clip last pressed. A press up to 1/8 of a grid step late still counts for that step, and the
playhead lands where it would have been. Cuts move the clip's playhead for good, as in mlr: the clip carries on from
there, also after leaving the view.

## Transpose

Audio clips are time-stretched and stay in sync. Synth and kit sounds move in their voices, so held notes follow, and
samples play faster or slower: higher is shorter, unless the sample is set to stretch. MIDI and CV clips send other
notes, and what's sounding stops at the change, so that no note hangs. Sequences record all of them.

The setting is on the track, so clips of one track share it, and it's for the performance: it changes neither the notes
nor the preset, and only audio clips save it. In a kit it reaches all sounds, not MIDI or gate drums.

## FX macros

Each pad of the bottom row's left half is heard by itself, as it sets everything the effect needs, and puts it all back
afterwards. A tap latches, the next tap releases, and holding makes it momentary. Leaving the view ends latched macros
too.

| Col | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Macro | low-pass | high-pass | dub delay | reverb | grain | sample rate reduction | flanger | phaser |

Page 3 of the menu sets the target: all the song's *SYNTH*, *KIT* or *AUDIO* clips, or the *MASTER*. Each column sits
under the button that picks it, so synth is synth, kit is kit, MIDI picks audio and CV picks master. Changing the target
ends any latched macro, as those belong to the old one. MIDI and CV clips have no audio FX.

The dub delay macro also brings its sync along, as the mod FX macros bring their type: dotted eighths, which is what
the delay's quantise lines up with at the rate the macro sets. Letting the macro go puts the sync back as it was, so
page 10 keeps whatever you set there.

Macros go to set values, whatever the param stood at before. Page 6 of the menu shows the values of the macro last
pressed, 0–50 as on the gold encoders, with its params on the synth, kit, MIDI and CV buttons — grain uses all four. A change applies at once if
the macro is on, and is saved with the song. Flanger and phaser also raise mod FX feedback, without
which songs, audio clips and kits skip the effect altogether.

Each macro is also a MIDI command, so a controller can play it from any view. Learn one by holding LEARN and hitting
its pad — while LEARN is held the row shows what is taken — or under *Settings → MIDI → Learn → Commands → Scrub FX n*. A
MIDI trigger is momentary, where a pad latches, and it goes to the same values page 6 sets. With *Community Features →
Scrub FX MIDI Out* on, pressing a pad sends the learned note or CC back out, so a controller's lights follow.

Page 7 is the LFO of the macro last pressed: *SHAPE* (off, sine, triangle, saw, square, S+H), *RATE* (4 bars to 1/32, in
step with the song) and *DEPTH*, also saved with the song. It moves the macro's first param, up and down around its
value: cutoff, delay amount, reverb send, crush, decimation or mod depth. It only runs on the *MASTER* target and while
the macro is on, and waits while a drop fades the macro in.

## The last three menu pages

Page 10 syncs the song's dub delay: *TYPE* (even, triplet, dotted) and *TIME*. Page 11 sets what the four beat repeat
pads repeat, *RPT1* to *RPT4*, anywhere from 1/1 to 1/256 and triplet or dotted with it (a `T` or `D` after the name);
the auto build follows the same four. Page 12 holds the two lengths: *RSMP* for both red pads of the top row — the
resample and a recorded loop — and *SEQ* for the automation last pressed. All of it is saved with the song, and a song saved before these existed keeps the rates and
lengths it always had.

## Drop builder

The bottom row's right half works while held. Beat repeat is a scrub loop measured in time, so it needs no buffer and
works on every kind of clip, MIDI included. With a clip picked by shift + its row, only that clip is affected, except
by stutter, which is always on the master. Letting go lands all clips back in step with the song, which ran on
underneath.

| Col | Function |
| --- | --- |
| 8–11 | beat repeat, by default at 1/4, 1/8, 1/16, 1/32 and settable on page 11: keeps repeating the slice it grabbed. Holding another pad changes the rate at its next line. With shift, only the track picked by the vertical encoder. A quick tap latches, holding is momentary |
| 12 | auto build: from the next line of the first rate, 2 × each of the four repeat rates (4 × the last) on the same slice, then the drop, right on time, even if still held. Letting go earlier drops at once |
| 13 | random all: every step jumps somewhere random. A clip's own random setting stays as it was. With shift, locks random on the clip picked instead |
| 14, 15 | stutter on the master, at two rates |

Recorded sequences pause for clips held by beat repeat, random all or shuffle, except their transpose, which carries
on under a beat repeat. Reverse stays as it was on the drop.

**Chain:** shift + an FX pad or the trance gate pad adds it to the drop chain, or takes it out; chained pads glow
brighter. It starts out empty, so a drop has no effects until you add some. An auto build fades the chain in over its length and ends it
on the tick of the drop, a held beat repeat brings it in at full strength until the last pad is let go. Whatever was
already on stays out of it and carries on after the drop.

## Trance gate

The pad at the bottom right of the sidebar chops the master output in time with the song: a tap latches, the next tap
releases, holding is momentary. Page 4 of the menu sets *RATE* (1/8, 1/16, 1/32) and *PATTERN* (straight, trance,
offbeat, dotted), 16 steps long. It comes after the master compressor, so the gaps don't make it pump, and cuts through
reverb tails too. Without a running clock it stays open. Leaving the view ends it.

## Resample to loop

The top row's pad 8 records the master output for as many bars as *RSMP* on page 12 says, from 1 to 64. The pad blinks
until the next bar, then records, then turns off as the new audio clip takes over: it plays on as a loop, soloed, in the
same tick. It appears at the top of the song and can be cut like any other clip. Its launch pad ends the solo and
brings everything else back — from the start of each clip, not where it would have got to, since a clip coming back
from inactive always begins at its own position zero.

**Shift + pad 8** records the same thing, but when the loop takes over, every other playing track is **stopped**
rather than soloed over. They are really off: no voices, no card reads, and nothing comes back by itself — launch what
you want again, one track at a time. It is the move for bouncing a mix down and carrying on from the loop.

The tracks keep playing while it records, and only end on the tick the loop starts — they have to, or the sample would
be silence. From the moment recording begins you can see it coming: every other track's launch pad blinks, armed to
stop. Aborting the recording lets them go again.

Pressing the pad again while armed or recording aborts and removes the clip. Recording carries on after leaving the
view. It takes a running clock, and nothing else recording or waiting to launch.

## Making clips, and recording loops

The view is not only for clips that already exist.

**Pad 10 of the top row** makes a clip of the same type song view would make (*Defaults → New Clip Type*, or the
last type made, and a synth where that would be audio or CV). It appears at the bottom of the list.

**The empty row** under the lowest clip does the same, and lands the clip in the row that was pressed. It is drawn as
a faint slot. The rows only reach as far as the first clip of the song, so an empty row is in view while the song has
fewer than six clips — building a set up from nothing, which is when it is wanted. With more than that, use pad 10.

**Pad 9 of the top row** makes an audio clip and records a loop into it from the input, for as many bars as *RSMP*
on page 12 says — the same length the resample uses. The pad blinks until the next bar, then records, then the clip
plays on as a loop, in step with the song, and can be cut and looped like any other. It takes the input the song
last used, as a clip made in song view does; set it per track the usual way (*hold the clip's launch pad → audio
source*). Pressing the pad again while it is armed or recording aborts and removes the clip.

The difference from *resample to loop* is only the source: pad 8 records the master and then takes over from
everything else, pad 9 records the input and is one loop among the others.

**Save while holding a clip's row** deletes that clip, which is the nearest thing to undo in this view — the Deluge's
own undo belongs to song view, so for that, leave with *song* and press *back* there. The last clip of a song and the
clip that sets sync scaling can't be deleted; the display says which.

## Playing the cells from MIDI

A row of sixteen keys or pads plays the cut cells of the chosen track — the track the vertical encoder picked, the
same one the menu pages are about. It works from anywhere, not only with the view open.

**Learning it:** *Settings → MIDI → Learn → Commands → Scrub Cut*, then play a note. That one note sets both the channel and
the bottom of the range: it and the fifteen notes above it become cells 1 to 16. Only those sixteen are taken —
anything else on that channel still plays whatever it played before. Pressing it again without sending anything
clears it.

**The gestures are the pad gestures**, and the two share the row, so a held note and a pad are one range:

| Played | Does |
| --- | --- |
| one note | cut: the track jumps to that cell and plays on from there, leaving any loop |
| hold one, play another | loop the range between them; the higher one first plays an audio clip's range backwards |
| the same note twice quickly | loop that one cell |

**Velocity sets the level of the track**, scaled between silence and the level it already has — so a full hit is
exactly as loud as you mixed it and nothing is ever louder. The level stays until the next hit, and a resync puts the
original back, as it already does for random and pitch.

Which page the display shows makes no difference: away from the view there is no page, so a note always means a cut.
Cuts played this way are recorded into the sequences like any other.

## Shuffle

The top row's pad 13 works while held. At every step, all the clips the drop builder would act on jump to **the same
place**, so they stay in phase with each other — where random all, on the pad below it, has each clip roll for
itself. The step is the one *STEP* on page 8 sets, per clip, and the place comes from the song's own position, so two
clips of the same length always land together.

Random settings, locks and the dice pages stay out of it: a shuffle only jumps.

## Auto fill

Page 5 of the menu switches fill mode by itself, for the last *FOR* bars of every *EVERY* bars, up to 64 each, counted
from the start of the song: every 8 for 1 fills bars 8, 16, 24 and so on. The synth, kit and MIDI buttons pick *AUTO*,
*EVERY* and *FOR*. It works on the tick, carries on after leaving the view, and is saved with the song. Only notes set to
fill react, not clips launching as fill.

## Random

Page 2 of the menu sets the random mode of the clip last pressed. *MODE* turns it on. At each step it then rolls three
times, each with its own chance from 0 (never) to 100 %:

| Column | Button | Does |
| --- | --- | --- |
| *SHUF* | kit | jumps to a random step, inside the clip's loop or otherwise anywhere in the clip |
| *RTRG* | MIDI | repeats the start of the step until the step is over, then carries on in time. Instrument clips play the notes at the step's start again, so a step with none stays silent. Not inside a loop |
| *PTCH* | CV | transposes the step by a random interval, starting from the transpose set on the SPEED page, and goes back to it on the next step that doesn't roll |

Page 8, *RND+*, sets the same clip's *STEP* (1/16 of the clip, or 1/16, 1/8, 1/4 note), the retrigger *RATE* (1/16,
1/32, 1/64, or one of those picked at random each time), the pitch *RANGE* (up to 2, 7 or 12 semitones either way,
or an octave up or down) and *REV*, the chance of an audio clip's step playing backwards, from its end to its start,
before it carries on in time. Transpose on synths, kits, MIDI and CV belongs to the track, as on the SPEED page, so two
of its clips share it. MIDI and CV notes sounding are cut off on each change of pitch.

Page 9, *DICE*:

| Column | Button | Does |
| --- | --- | --- |
| *RAMP* | synth | off, up or down: the repeats of a retriggered step climb or fall to an octave by the last one |
| *PITCH* | kit | *CHROM* or *KEY*. In key, synths, MIDI and CV move each note by degrees of the song's scale (by a degree, up to 4, or up to an octave of the scale), so melodies stay in key. Kits and audio clips move as a whole by an interval the scale has |
| *LOCK* | MIDI | 1, 2 or 4 bars for the lock pad |

Shift + the random all pad (bottom row, column 13) locks random on the clip picked: the last whole 1, 2 or 4 bars that
were rolled play again and again, so a good roll can be kept. Done again, random rolls on. The pad glows dim while
random is on and bright while locked, and shift + a clip's resync pad turns random on or off for that clip alone. A lock covers up to 64 steps and ends on stop, resync, turning random off or changing *STEP*.

All settings are saved with the song, the lock isn't. Resync turns random off and puts the pitch back.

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

Cuts, loops, resyncs and the reverse and interval pads of the SPEED page are recorded, across all clips. The *LEN*
column of page 1 sets how long a new recording is: with *BARS* it is rounded to whole bars, with *FREE* it ends where
you end it, on the quantise grid (or exactly there with quantise off), and with 1 to 32 bars it ends itself there, so
it needs no second press. *SEQ* on page 12 stretches the one last pressed afterwards, along the same bar ladder:
shortening folds its later cuts back into the loop and lengthening leaves a gap, and since the cuts stay put, turning
back brings the pattern back.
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
- The drop chain and trance gate aren't recorded or saved. The gate is only on the master.
- While a resample records, normally launched clips wait for its end. Shift + launch still starts them at once.
- A resample includes master FX and the metronome, and a master effect still on when it plays is applied a second time.
- A resampled loop has no crossfade at its end, so reverb tails stop there and it may click.
- Only one of the two red pads records at a time, and neither starts without a running clock or while something else
  is recording or waiting to launch. The display says BUSY.
- Shift + resample stops clips of an exclusively launched section too, where a section launch would only disarm them.
- Neither soloing nor stopping brings a track back in phase: a clip that becomes active again starts at its own zero.
- The sixteen notes of the cut range are used up: they reach neither MIDI follow nor an instrument.
- Pads carry no velocity and leave the level alone, so after mixed playing it sits where the last note left it. A
  level with automation on it goes back to following that at the automation's next node.
- A MIDI cut onto an armed sequence slot starts that recording, and a full one can pop up FULL, even with the view
  closed. That is the pads' own behaviour, just visible from elsewhere.
- The learned scrub commands sit in their own NVRAM bytes, which moved once when c1.4 claimed 201-204 for the encoder
  acceleration caps. They are carried over on the first start after that update; if one is missing, learn it again and
  leave the settings menu, which saves it.
- Making a clip clears the Deluge's undo history, as it does in song view.
- A clip made in this view goes to the bottom of the song's list, not next to the clip that was picked.
- A recorded loop has the length page 12 sets and doesn't auto-extend: the record button plays no part in it.
- A shuffle lines clips up by their own step setting, so clips of different lengths or step rates land apart.
- Auto fill only runs in song mode. Letting go of a held fill button during it ends that fill early, and its end can
  cut off a held button.
- An LFO overrides master automation of its param while the macro is on.
- Transposing up plays samples faster, which at +24 reads the card four times as fast. Long kit samples may cost voices.
- Firmware without this feature ignores sequences, and they are lost if the song is saved there.
