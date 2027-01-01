# Novation SL MkII bridge for MIDI Follow Mode

Python script for a computer that both the SL MkII and the Deluge are connected to. It

- plays the Deluge from the SL's keys, pads, pitch and mod wheel and sustain pedal
- turns the SL's encoders, pots and sliders into the CCs of 24 parameters of the active clip
- shows the names and values of these parameters on the SL's LCD, including changes made on the Deluge
- shows the encoder values on the LED rings

No firmware change is needed.

> **Status:** the messages follow Novation's "SLMKII MIDI Programmer's Reference" (edition 0.23), but have only been tested with simulated MIDI ports so far, not with the hardware.

## Installation

Needs Python 3.10 or newer. On a Mac, 3.12 is the easiest choice: `python-rtmidi` 1.5.8 has no ready-made package for 3.13.

```bash
python3.12 -m venv venv
```

```bash
venv/bin/pip install -r requirements.txt
```

## Deluge settings

Under `SETTINGS > MIDI > MIDI-Follow`:

- **Channel A:** the channel you pass to the bridge with `--channel`, e.g. 1
- **Feedback > Channel:** A
- **Feedback > Automation Feedback:** optional, shows automated values as they move
- **Feedback > Filter Responses:** disabled. Otherwise the Deluge ignores a knob for up to a second after sending feedback for it. The bridge never sends feedback back, so the filter is not needed.

Leave MIDI takeover on `Jump`. In the other modes the Deluge may not take over the value you dialled in, and the display would show the wrong one.

## SL controls

You do not need to set up a template on the SL. The bridge switches it to its Ableton template, whose controls send fixed CCs on port 2, and translates them. With the default `layout.json`:

| | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| **Encoders** (left LCD half) | LPF Freq | LPF Res | HPF Freq | HPF Res | Env1 Atk | Env1 Dec | Env1 Sus | Env1 Rel |
| **Pots** (left LCD half) | OscA Vol | OscB Vol | Noise | WaveFold | Porta | LFO1 Rt | Bass | Treble |
| **Sliders** (right LCD half) | Dly Rate | Dly Fdbk | Reverb | FX Rate | FX Depth | FX Fdbk | Volume | Pan |

The SL MkII has one LCD and switches between its left and right half by itself, depending on the control you used last. The left half shows either the encoders or the pots, again whichever you used last.

Before you start, quit everything else that uses the SL: the Automap server, and the SL control surface in Ableton Live. Also turn off any direct routing from the SL to the Deluge in your DAW, or every note arrives twice.

## Usage

List the ports:

```bash
venv/bin/python bridge.py --list
```

The names in the following commands are examples. A unique part of the port name is enough. Check the SL first:

```bash
venv/bin/python bridge.py --probe --sl-keys "SL MkII Port 1" --sl-control "SL MkII Port 2"
```

This writes a test text to the LCD and prints everything the SL sends. Then start the bridge:

```bash
venv/bin/python bridge.py --sl-keys "SL MkII Port 1" --sl-control "SL MkII Port 2" --deluge "Deluge Port 1" --channel 1
```

Add `--terminal` to see the LCD contents in the terminal as well.

If you changed `SETTINGS/MIDIFollow.XML` on the SD card, pass a copy of it with `--map MIDIFollow.XML`. To control other parameters, edit `layout.json`. It uses the same names as `MIDIFollow.XML`.

## Limitations

- Values show `--` until the Deluge sends feedback, and encoders do nothing until then. Switch to another clip once after starting the bridge. Pots and sliders work right away.
- MIDI Follow feedback contains neither the clip name nor the type of clip. A parameter that the active clip does not have keeps its last value.
- The SL's buttons have no function yet.

## Tests

```bash
venv/bin/pip install pytest
```

```bash
venv/bin/python -m pytest
```
