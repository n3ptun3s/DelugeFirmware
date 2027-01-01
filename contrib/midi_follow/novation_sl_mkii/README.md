# Novation SL MkII bridge for MIDI Follow Mode

Python script for a computer that both the SL MkII and the Deluge are connected to. It

- forwards notes, pitch bend, aftertouch and CCs from the SL to the Deluge
- shows the name and current value of 16 parameters of the active clip, including changes made on the Deluge

No firmware change is needed.

> **Status:** the names and values are shown in the terminal. Writing them to the SL's own LCDs is not implemented yet, because the SysEx format still has to be checked against Novation's "SLMKII MIDI Programmer's Reference". The script has only been tested with simulated MIDI ports so far, not with the hardware.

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

- **Channel A:** the channel your SL sends on, e.g. 1
- **Feedback > Channel:** A
- **Feedback > Automation Feedback:** optional, shows automated values as they move
- **Feedback > Filter Responses:** disabled. Otherwise the Deluge ignores a knob for up to a second after sending feedback for it. The bridge never sends feedback back, so the filter is not needed.

Leave MIDI takeover on `Jump`. In the other modes the Deluge may not take over the value you dialled in, and the display would show the wrong one.

## SL settings

Use a normal template, not Automap. Set the channel to the same one as above, and set each control to the CC of its parameter, sending absolute values from 0 to 127. With the default mapping and `layout.json`:

| | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| **Left** | LPF Freq | LPF Res | HPF Freq | HPF Res | Env1 Atk | Env1 Dec | Env1 Sus | Env1 Rel |
| CC | 74 | 71 | 81 | 82 | 73 | 75 | 76 | 72 |
| **Right** | Dly Rate | Dly Fdbk | Reverb | FX Rate | FX Depth | FX Fdbk | Volume | Pan |
| CC | 53 | 52 | 91 | 16 | 93 | 17 | 7 | 10 |

Turn off any direct routing between the two devices in your DAW, or every note arrives twice.

## Usage

List the ports:

```bash
venv/bin/python bridge.py --list
```

Start the bridge. A unique part of the port name is enough:

```bash
venv/bin/python bridge.py --sl "SL MkII Port 1" --deluge "Deluge Port 1" --channel 1
```

If you changed `SETTINGS/MIDIFollow.XML` on the SD card, pass a copy of it with `--map MIDIFollow.XML`. To show other parameters, edit `layout.json`. It uses the same names as `MIDIFollow.XML`.

## Limitations

- Values show `--` until the Deluge sends feedback. Switch to another clip once after starting the bridge.
- MIDI Follow feedback contains neither the clip name nor the type of clip. A parameter that the active clip does not have keeps its last value.

## Tests

```bash
venv/bin/pip install pytest
```

```bash
venv/bin/python -m pytest
```
