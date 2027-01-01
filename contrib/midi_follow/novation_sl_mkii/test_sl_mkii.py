"""Checks the SL MkII messages against the examples in the Programmer's Reference."""

from pathlib import Path

import bridge as b
import pytest
import sl_mkii
from follow_map import load_param_to_cc

# Page 23, without F0 and F7. That example uses the Automap template (02).
MANUAL_EXAMPLE = bytes.fromhex(
    "00 20 29 03 03 12 00 02 00 02 02 04 01 09 01 04 42 75 74 74 6F 6E"
    "20 32 00 01 09 03 04 20 20 20 31 00 01 12 01 04 42 75 74 74 6F 6E 20"
    "33 00 01 12 03 04 20 20 20 4F 4E 00"
)


class Recorder:
    def __init__(self):
        self.sysex = []
        self.ccs = []

    def display(self):
        return sl_mkii.LcdDisplay(
            self.sysex.append, lambda cc, value: self.ccs.append((cc, value))
        )

    def clear(self):
        self.sysex.clear()
        self.ccs.clear()


@pytest.fixture
def recorder():
    return Recorder()


@pytest.fixture
def bridge():
    layout = b.load_layout(
        Path(__file__).resolve().parent / "layout.json", load_param_to_cc()
    )
    return b.Bridge(layout, channel=0, deluge_out=None)


def test_lcd_message_matches_manual(monkeypatch):
    monkeypatch.setattr(sl_mkii, "ABLETON_TEMPLATE", 0x02)
    message = sl_mkii.lcd_message(
        (0x02, 0x04),
        sl_mkii.lcd_text(9, 1, "Button 2"),
        sl_mkii.lcd_text(9, 3, "   1"),
        sl_mkii.lcd_text(18, 1, "Button 3"),
        sl_mkii.lcd_text(18, 3, "   ON"),
    )
    assert bytes(message) == MANUAL_EXAMPLE


def test_online_messages():
    assert bytes(sl_mkii.online_message(True)).hex() == "0020290303120004000101"
    assert bytes(sl_mkii.online_message(False)).hex() == "0020290303120004000100"


def test_parse_online():
    assert sl_mkii.parse_online(sl_mkii.online_message(True)) is True
    assert sl_mkii.parse_online(sl_mkii.online_message(False)) is False
    automap = bytes.fromhex("0020290303120002000101")
    assert sl_mkii.parse_online(automap) is None
    assert sl_mkii.parse_online(b"") is None


@pytest.mark.parametrize(
    "value, clicks", [(0x01, 1), (0x02, 2), (0x41, -1), (0x45, -5)]
)
def test_encoder_clicks(value, clicks):
    assert sl_mkii.encoder_clicks(value) == clicks


def test_ring_level():
    assert [sl_mkii.ring_level(v) for v in (0, 1, 127)] == [0, 1, 11]


def test_only_changes_are_drawn(bridge, recorder):
    display = recorder.display()
    display.open()
    display.show(bridge)
    recorder.clear()

    display.show(bridge)
    assert recorder.sysex == []
    assert recorder.ccs == []

    bridge.values[71] = 127  # LPF resonance, the second encoder
    display.show(bridge)
    assert recorder.sysex == [sl_mkii.lcd_message(sl_mkii.lcd_text(9, 3, "127      "))]
    assert recorder.ccs == [(0x71, 11)]


def test_redraws_everything_after_coming_back_online(bridge, recorder):
    display = recorder.display()
    display.open()
    display.show(bridge)
    display.set_online(False)
    recorder.clear()

    display.show(bridge)
    assert recorder.sysex == []

    display.set_online(True)
    display.show(bridge)
    assert len(recorder.sysex) == 1 + sl_mkii.LCD_LINES  # clear, then each line


def test_all_bytes_are_valid_midi_data(bridge, recorder):
    display = recorder.display()
    display.open()
    display.show(bridge)
    display.close()
    assert all(0 <= byte < 128 for message in recorder.sysex for byte in message)


def test_close_turns_rings_off_and_goes_offline(recorder):
    display = recorder.display()
    display.open()
    recorder.clear()
    display.close()
    assert recorder.ccs == [(cc, 0) for cc in range(0x70, 0x78)]
    assert recorder.sysex == [sl_mkii.online_message(False)]
