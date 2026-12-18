# Visual Metronome

The four instrument buttons — **synth, kit, MIDI, CV** — count the beat while playback runs: synth on the one, kit on
the two, MIDI on the three, CV on the four. One of them is lit at a time, so you read the count and not just the
pulse.

Turn it on under *Settings → Community Features → Visual Metronome* (7-segment: *VMET*). It is off by default.

**It does not need the audible metronome.** The count follows the song's quarter notes whether or not the metronome
is sounding, so it works as a silent one. If the metronome is on, both come from the same beat, which includes the
offset the metronome takes from the moment it was switched on.

While it counts, those four buttons are the metronome's. Playback stopping hands them back, and so does switching the
feature off: they go back to showing the type of the clip you are in, which is the only thing they otherwise say.

## Limits

- The count assumes four beats to the bar, as the audible metronome's accent does.
- It runs in every view, the sound editor and the browsers included, where those four buttons otherwise show
  something else or blink. Nothing is lost, but their own picture only returns at the next thing that redraws it.
- A count-in counts too, from its own start.
