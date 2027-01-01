"""Run with: python3 -m pytest (needs mido, but no MIDI hardware)."""

import io
import queue
from pathlib import Path

import bridge as b
import pytest
from follow_map import DEFAULT_PARAM_TO_CC, SHORT_NAMES, load_param_to_cc
from mido import Message

HERE = Path(__file__).resolve().parent


class FakePort:
    def __init__(self):
        self.sent = []

    def send(self, message):
        self.sent.append(message)


@pytest.fixture
def port():
    return FakePort()


@pytest.fixture
def bridge(port):
    layout = b.load_layout(HERE / "layout.json", load_param_to_cc())
    return b.Bridge(layout, channel=0, deluge_out=port)


def cc(control, value, channel=0):
    return Message("control_change", channel=channel, control=control, value=value)


def test_xml_mapping(tmp_path):
    xml = tmp_path / "MIDIFollow.XML"
    xml.write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n<defaults>\n<defaultCCMappings>\n'
        "<lpfFrequency>22</lpfFrequency>\n<hpfFrequency>255</hpfFrequency>\n"
        "</defaultCCMappings>\n</defaults>\n"
    )
    assert load_param_to_cc(xml) == {"lpfFrequency": 22}


def test_invalid_cc_is_rejected(tmp_path):
    xml = tmp_path / "MIDIFollow.XML"
    xml.write_text(
        "<defaults><defaultCCMappings><pan>200</pan></defaultCCMappings></defaults>"
    )
    with pytest.raises(ValueError, match="pan"):
        load_param_to_cc(xml)


def test_defaults_use_each_cc_once():
    assert len(set(DEFAULT_PARAM_TO_CC.values())) == len(DEFAULT_PARAM_TO_CC)


def test_short_names_fit():
    assert all(len(name) < b.FIELD_WIDTH for name in SHORT_NAMES.values())


def test_layout_rejects_unmapped_param():
    with pytest.raises(ValueError, match="lpfFrequency"):
        b.load_layout(HERE / "layout.json", {})


@pytest.mark.parametrize(
    "text, expected",
    [("Pan", "Pan      "), ("LongerThanField", "LongerTh "), ("Größe", "Gr??e    ")],
)
def test_format_field(text, expected):
    assert b.format_field(text) == expected


def test_sl_is_forwarded_and_shown(bridge, port):
    messages = [
        Message("note_on", note=60, velocity=90),
        cc(74, 87),
        Message("pitchwheel", pitch=100),
        Message("aftertouch", value=5),
        Message("note_off", note=60),
    ]
    for message in messages:
        bridge.from_sl(message)
    assert port.sent == messages
    names, values = bridge.rows("left")
    assert names.startswith("LPF Freq ")
    assert values.startswith("87       ")


def test_clock_and_sysex_are_not_forwarded(bridge, port):
    bridge.from_sl(Message("clock"))
    bridge.from_sl(Message("sysex", data=[0, 32, 41]))
    assert port.sent == []


def test_feedback_is_shown_but_never_sent_back(bridge, port):
    bridge.from_deluge(cc(74, 12))
    assert port.sent == []
    assert bridge.rows("left")[1].startswith("12 ")


def test_other_channels_and_repeats_do_not_redraw(bridge):
    bridge.from_deluge(cc(74, 12))
    bridge.dirty = False
    bridge.from_deluge(cc(74, 12))
    bridge.from_deluge(cc(74, 99, channel=3))
    assert not bridge.dirty


def test_held_notes_are_released(bridge, port):
    bridge.from_sl(Message("note_on", note=60, velocity=90))
    bridge.from_sl(Message("note_on", note=64, velocity=90))
    bridge.from_sl(Message("note_on", note=60, velocity=0))
    port.sent.clear()
    bridge.release_held_notes(lambda c, n: Message("note_off", channel=c, note=n))
    assert port.sent == [Message("note_off", note=64)]


def test_redraw_is_throttled_and_ends_on_latest_value(bridge):
    now = [100.0]
    drawn = []

    class Events:
        """100 quick value changes, one per millisecond, then silence."""

        def __init__(self):
            self.pending = list(range(100))

        def get(self, timeout):
            if self.pending:
                now[0] += 0.001
                return bridge.from_deluge, cc(74, self.pending.pop(0))
            if timeout is None:
                raise KeyboardInterrupt
            now[0] += timeout
            raise queue.Empty

    class Display:
        def show(self, shown):
            drawn.append(shown.rows("left")[1].split()[0])

    with pytest.raises(KeyboardInterrupt):
        b.run(bridge, Display(), Events(), clock=lambda: now[0])
    assert len(drawn) <= 6
    assert drawn[-1] == "99"


def test_terminal_display_redraws_in_place(bridge):
    stream = io.StringIO()
    display = b.TerminalDisplay(stream)
    display.show(bridge)
    display.show(bridge)
    assert stream.getvalue().count("\x1b[5A") == 1


def test_find_port():
    names = ["Deluge Port 1", "Deluge Port 2", "SL MkII Port 1"]
    assert b.find_port(names, "sl mkii") == "SL MkII Port 1"
    with pytest.raises(ValueError, match="several"):
        b.find_port(names, "deluge")
    with pytest.raises(ValueError, match="no port"):
        b.find_port(names, "launchkey")
