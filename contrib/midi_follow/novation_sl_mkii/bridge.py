"""Bridge between a Novation SL MkII and the Deluge's MIDI Follow mode.

Forwards what is played on the SL to the Deluge and shows the names and values of the mapped
parameters. See README.md.
"""

import argparse
import json
import queue
import sys
import time
from pathlib import Path

from follow_map import load_param_to_cc, short_name

FORWARDED_TYPES = {
    "note_on",
    "note_off",
    "polytouch",
    "aftertouch",
    "pitchwheel",
    "control_change",
}
FIELD_WIDTH = 9
REDRAW_INTERVAL = 1 / 30


def format_field(text, width=FIELD_WIDTH):
    """Exactly `width` printable ASCII characters, the last one blank to separate fields."""
    printable = "".join(c if " " <= c <= "~" else "?" for c in text)
    return printable[: width - 1].ljust(width)


def load_layout(path, param_to_cc):
    """Return {side: [(name, cc), ...]}."""
    layout = json.loads(Path(path).read_text(encoding="utf-8"))
    result = {}
    for side in ("left", "right"):
        slots = []
        for param in layout[side]:
            if param not in param_to_cc:
                raise ValueError(f"{path}: '{param}' is not mapped to a CC")
            slots.append((short_name(param), param_to_cc[param]))
        result[side] = slots
    return result


class Bridge:
    """Routing and state. Ports only need a send() method, which keeps this testable."""

    def __init__(self, layout, channel, deluge_out):
        self.layout = layout
        self.channel = channel  # 0-15
        self.deluge_out = deluge_out
        self.shown_ccs = {cc for slots in layout.values() for _, cc in slots}
        self.values = {}
        self.held_notes = set()
        self.dirty = True

    def from_sl(self, message):
        if message.type not in FORWARDED_TYPES:
            return
        self.deluge_out.send(message)
        if message.type == "note_on" and message.velocity > 0:
            self.held_notes.add((message.channel, message.note))
        elif message.type in ("note_on", "note_off"):
            self.held_notes.discard((message.channel, message.note))
        # The Deluge sends no feedback for CCs it received, so remember them here.
        self._remember(message)

    def from_deluge(self, message):
        """Feedback only updates the display. Sending it on could start a feedback loop."""
        self._remember(message)

    def _remember(self, message):
        if message.type != "control_change" or message.channel != self.channel:
            return
        if message.control not in self.shown_ccs:
            return
        if self.values.get(message.control) != message.value:
            self.values[message.control] = message.value
            self.dirty = True

    def rows(self, side):
        """Return the (names, values) text rows of one LCD."""
        slots = self.layout[side]
        names = "".join(format_field(name) for name, _ in slots)
        values = "".join(
            format_field(str(self.values.get(cc, "--"))) for _, cc in slots
        )
        return names, values

    def release_held_notes(self, make_note_off):
        for channel, note in sorted(self.held_notes):
            self.deluge_out.send(make_note_off(channel, note))
        self.held_notes.clear()


class TerminalDisplay:
    """Shows the LCD contents in the terminal."""

    def __init__(self, stream=sys.stdout):
        self.stream = stream
        self.lines_drawn = 0

    def show(self, bridge):
        lines = [*bridge.rows("left"), "", *bridge.rows("right")]
        if self.lines_drawn:
            self.stream.write(f"\x1b[{self.lines_drawn}A")
        for line in lines:
            self.stream.write(f"\x1b[2K{line}\n")
        self.stream.flush()
        self.lines_drawn = len(lines)


def run(bridge, display, events, clock=time.monotonic):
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
    parser.add_argument("--sl", help="SL MkII input port (name or unique part of it)")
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
    args = parser.parse_args(argv)
    if not args.list and not (args.sl and args.deluge):
        parser.error("--sl and --deluge are required (see --list)")
    return args


def main():
    args = parse_args()
    import mido

    if args.list:
        print("Inputs:", *mido.get_input_names(), sep="\n  ")
        print("Outputs:", *mido.get_output_names(), sep="\n  ")
        return

    try:
        layout = load_layout(args.layout, load_param_to_cc(args.map))
        sl_in_name = find_port(mido.get_input_names(), args.sl)
        deluge_in_name = find_port(mido.get_input_names(), args.deluge)
        deluge_out_name = find_port(mido.get_output_names(), args.deluge)
    except (OSError, ValueError, SyntaxError) as error:
        sys.exit(f"Error: {error}")

    events = queue.Queue()
    with mido.open_output(deluge_out_name) as deluge_out:
        bridge = Bridge(layout, args.channel - 1, deluge_out)
        with (
            mido.open_input(
                sl_in_name, callback=lambda m: events.put((bridge.from_sl, m))
            ),
            mido.open_input(
                deluge_in_name, callback=lambda m: events.put((bridge.from_deluge, m))
            ),
        ):
            print(f"{sl_in_name} -> {deluge_out_name}. Stop with Ctrl+C.\n")
            try:
                run(bridge, TerminalDisplay(), events)
            except KeyboardInterrupt:
                pass
            finally:
                bridge.release_held_notes(
                    lambda channel, note: mido.Message(
                        "note_off", channel=channel, note=note
                    )
                )


if __name__ == "__main__":
    main()
