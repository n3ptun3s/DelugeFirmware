"""Bridge between a Novation SL MkII and the Deluge's MIDI Follow mode.

Plays the Deluge from the SL and shows the names and values of the mapped parameters on the SL's
LCD. See README.md.
"""

import argparse
import json
import queue
import sys
import time
from pathlib import Path

import sl_mkii
from follow_map import load_param_to_cc, short_name

FORWARDED_TYPES = {"note_on", "note_off", "polytouch", "aftertouch", "pitchwheel"}
FORWARDED_CCS = {1, 64}  # mod wheel, sustain pedal
REDRAW_INTERVAL = 1 / 30


def format_field(text, width=sl_mkii.FIELD_WIDTH):
    """Exactly `width` printable ASCII characters, the last one blank to separate fields."""
    printable = "".join(c if " " <= c <= "~" else "?" for c in text)
    return printable[: width - 1].ljust(width)


def load_layout(path, param_to_cc):
    """Return {group: [(name, cc), ...]}."""
    layout = json.loads(Path(path).read_text(encoding="utf-8"))
    result = {}
    for group in sl_mkii.CONTROL_CCS:
        params = layout.get(group, [])
        if len(params) != sl_mkii.CONTROLS_PER_GROUP:
            raise ValueError(f"{path}: '{group}' must list 8 parameters")
        for param in params:
            if param not in param_to_cc:
                raise ValueError(f"{path}: '{param}' is not mapped to a CC")
        result[group] = [(short_name(param), param_to_cc[param]) for param in params]
    return result


class Bridge:
    """Routing and state. The port only needs a send() method, which keeps this testable."""

    def __init__(self, layout, channel, deluge_out):
        self.layout = layout
        self.channel = channel  # 0-15
        self.deluge_out = deluge_out
        self.shown_ccs = {cc for slots in layout.values() for _, cc in slots}
        self.values = {}
        self.held_notes = set()
        self.left_group = "encoders"  # encoders and pots share the left half of the LCD
        self.dirty = True

    def from_sl_keys(self, message):
        """Forward what is played, on the MIDI Follow channel. Everything else is dropped."""
        is_forwarded_cc = (
            message.type == "control_change" and message.control in FORWARDED_CCS
        )
        if message.type not in FORWARDED_TYPES and not is_forwarded_cc:
            return
        self.deluge_out.send(message.copy(channel=self.channel))
        if message.type == "note_on" and message.velocity > 0:
            self.held_notes.add(message.note)
        elif message.type in ("note_on", "note_off"):
            self.held_notes.discard(message.note)

    def from_sl_control(self, message):
        """Translate encoders, pots and sliders. Their own CCs mean something else to the Deluge."""
        control = None
        if message.type == "control_change":
            control = sl_mkii.control_for_cc(message.control)
        if control is None:
            self.from_sl_keys(message)
            return

        group, index = control
        if group != "sliders" and group != self.left_group:
            self.left_group = group
            self.dirty = True

        cc = self.layout[group][index][1]
        value = message.value
        if group == "encoders":
            old_value = self.values.get(cc)
            if old_value is None:
                return  # starting from a made-up value would make the sound jump
            clicks = sl_mkii.encoder_clicks(message.value)
            value = min(127, max(0, old_value + clicks))
            if value == old_value:
                return
        self.deluge_out.send(
            message.copy(channel=self.channel, control=cc, value=value)
        )
        # The Deluge sends no feedback for CCs it received, so remember them here.
        self._remember(cc, value)

    def from_deluge(self, message):
        """Feedback only updates the display. Sending it on could start a feedback loop."""
        if message.type == "control_change" and message.channel == self.channel:
            self._remember(message.control, message.value)

    def _remember(self, cc, value):
        if cc in self.shown_ccs and self.values.get(cc) != value:
            self.values[cc] = value
            self.dirty = True

    def lines(self):
        """The text fields of the 4 LCD lines: left names, right names, left and right values."""
        groups = [self.layout[self.left_group], self.layout["sliders"]]
        names = [[format_field(name) for name, _ in slots] for slots in groups]
        values = [
            [format_field(str(self.values.get(cc, "--"))) for _, cc in slots]
            for slots in groups
        ]
        return names + values

    def encoder_values(self):
        return [self.values.get(cc, 0) for _, cc in self.layout["encoders"]]

    def release_held_notes(self, make_note_off):
        for note in sorted(self.held_notes):
            self.deluge_out.send(make_note_off(self.channel, note))
        self.held_notes.clear()


class TerminalDisplay:
    """Shows the LCD contents in the terminal."""

    def __init__(self, stream=sys.stdout):
        self.stream = stream
        self.lines_drawn = 0

    def show(self, bridge):
        left_names, right_names, left_values, right_values = map(
            "".join, bridge.lines()
        )
        lines = [left_names, left_values, "", right_names, right_values]
        if self.lines_drawn:
            self.stream.write(f"\x1b[{self.lines_drawn}A")
        for line in lines:
            self.stream.write(f"\x1b[2K{line}\n")
        self.stream.flush()
        self.lines_drawn = len(lines)


def run(bridge, displays, events, clock=time.monotonic):
    """Forward events as they arrive and redraw at a limited rate. Runs until interrupted."""
    next_redraw = 0.0
    while True:
        timeout = max(0.0, next_redraw - clock()) if bridge.dirty else None
        try:
            handler, message = events.get(timeout=timeout)
        except queue.Empty:
            pass
        else:
            handler(message)
        if bridge.dirty and clock() >= next_redraw:
            bridge.dirty = False
            for display in displays:
                display.show(bridge)
            next_redraw = clock() + REDRAW_INTERVAL


def find_port(names, wanted):
    """Exact name, or else a case-insensitive part of exactly one name."""
    if wanted in names:
        return wanted
    matches = [name for name in names if wanted.lower() in name.lower()]
    if len(matches) != 1:
        problem = "matches several ports" if matches else "matches no port"
        raise ValueError(f"'{wanted}' {problem}. Available: {', '.join(names) or '-'}")
    return matches[0]


def parse_args(argv=None):
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--list", action="store_true", help="list MIDI ports and exit")
    parser.add_argument(
        "--probe",
        action="store_true",
        help="write a test text to the LCD and print what the SL sends (needs no Deluge)",
    )
    parser.add_argument(
        "--sl-keys", help="port 1 of the SL (name or unique part of it)"
    )
    parser.add_argument(
        "--sl-control", help="port 2 of the SL (name or unique part of it)"
    )
    parser.add_argument("--deluge", help="Deluge port (name or unique part of it)")
    parser.add_argument(
        "--channel",
        type=int,
        choices=range(1, 17),
        default=1,
        metavar="1-16",
        help="MIDI Follow channel (default: 1)",
    )
    parser.add_argument(
        "--map", help="MIDIFollow.XML from the SD card (default: firmware defaults)"
    )
    parser.add_argument("--layout", default=here / "layout.json", help="layout file")
    parser.add_argument(
        "--terminal", action="store_true", help="also show the LCD in the terminal"
    )
    args = parser.parse_args(argv)
    if not args.list:
        if not (args.sl_keys and args.sl_control):
            parser.error("--sl-keys and --sl-control are required (see --list)")
        if not (args.probe or args.deluge):
            parser.error("--deluge is required (see --list)")
    return args


def make_lcd(mido, port):
    def send_cc(cc, value):
        port.send(
            mido.Message(
                "control_change",
                channel=sl_mkii.ABLETON_CHANNEL,
                control=cc,
                value=value,
            )
        )

    return sl_mkii.LcdDisplay(
        send_sysex=lambda data: port.send(mido.Message("sysex", data=data)),
        send_cc=send_cc,
    )


def probe(mido, keys_name, control_in_name, control_out_name):
    """Check which messages the SL understands and sends."""
    received = queue.Queue()
    with (
        mido.open_output(control_out_name) as control_out,
        mido.open_input(keys_name, callback=lambda m: received.put(("keys", m))),
        mido.open_input(
            control_in_name, callback=lambda m: received.put(("control", m))
        ),
    ):
        lcd = make_lcd(mido, control_out)
        try:
            lcd.open()
            for line in range(1, sl_mkii.LCD_LINES + 1):
                text = sl_mkii.lcd_text(0, line, f"Deluge LCD line {line}")
                lcd.send_sysex(sl_mkii.lcd_message(text))
            for index in range(sl_mkii.CONTROLS_PER_GROUP):
                lcd.send_cc(sl_mkii.RING_VALUE_CC + index, index + 1)
            print("The LCD should show 'Deluge LCD line 1' and 'line 3' on the left,")
            print("'line 2' and 'line 4' on the right (move a slider to see them).")
            print("Now use the controls. Stop with Ctrl+C.\n")
            while True:
                port, message = received.get()
                if message.type not in ("clock", "active_sensing"):
                    print(f"{port:8}{message.hex()}   ({message.type})")
        except KeyboardInterrupt:
            pass
        finally:
            lcd.close()


def main():
    args = parse_args()
    import mido

    if args.list:
        print("Inputs:", *mido.get_input_names(), sep="\n  ")
        print("Outputs:", *mido.get_output_names(), sep="\n  ")
        return

    try:
        inputs, outputs = mido.get_input_names(), mido.get_output_names()
        keys_name = find_port(inputs, args.sl_keys)
        control_in_name = find_port(inputs, args.sl_control)
        control_out_name = find_port(outputs, args.sl_control)
        if keys_name == control_in_name:
            raise ValueError("--sl-keys and --sl-control are the same port")
        if args.probe:
            probe(mido, keys_name, control_in_name, control_out_name)
            return
        layout = load_layout(args.layout, load_param_to_cc(args.map))
        deluge_in_name = find_port(inputs, args.deluge)
        deluge_out_name = find_port(outputs, args.deluge)
    except (OSError, ValueError, SyntaxError) as error:
        sys.exit(f"Error: {error}")

    events = queue.Queue()
    with (
        mido.open_output(deluge_out_name) as deluge_out,
        mido.open_output(control_out_name) as control_out,
    ):
        bridge = Bridge(layout, args.channel - 1, deluge_out)
        lcd = make_lcd(mido, control_out)
        displays = [lcd]
        if args.terminal:
            displays.append(TerminalDisplay())

        def from_control_port(message):
            if message.type != "sysex":
                bridge.from_sl_control(message)
                return
            online = sl_mkii.parse_online(message.data)
            if online is not None:
                lcd.set_online(online)
                bridge.dirty = True

        def listen(name, handler):
            return mido.open_input(name, callback=lambda m: events.put((handler, m)))

        with (
            listen(keys_name, bridge.from_sl_keys),
            listen(control_in_name, from_control_port),
            listen(deluge_in_name, bridge.from_deluge),
        ):
            print(f"{keys_name} + {control_in_name} -> {deluge_out_name}")
            print("Stop with Ctrl+C.\n")
            try:
                lcd.open()
                run(bridge, displays, events)
            except KeyboardInterrupt:
                pass
            finally:
                bridge.release_held_notes(
                    lambda channel, note: mido.Message(
                        "note_off", channel=channel, note=note
                    )
                )
                lcd.close()


if __name__ == "__main__":
    main()
