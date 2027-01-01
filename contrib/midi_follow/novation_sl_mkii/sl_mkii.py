"""SL MkII protocol. Page numbers refer to Novation's "SLMKII MIDI Programmer's Reference", 0.23.

The Ableton template is used rather than the Automap one, because Automap sends its control
changes to a hidden USB port, while the Ableton template uses the normal port 2 (pages 4 and 6).
"""

ABLETON_TEMPLATE = 0x04
ABLETON_CHANNEL = 0  # MIDI channel 1 (page 6)

# Without the leading F0 and trailing F7, as mido expects it (pages 7 and 20).
SYSEX_ID = (0x00, 0x20, 0x29, 0x03, 0x03)
SYSEX_VERSION = (0x12, 0x00)
CMD_ONLINE = 0x01
CMD_LCD = 0x02

# First CC of each group of 8 controls (pages 9 and 11).
CONTROL_CCS = {"encoders": 0x38, "pots": 0x08, "sliders": 0x10}
CONTROLS_PER_GROUP = 8

# LED rings (pages 17 and 18). Mode 0 is a band that grows clockwise.
RING_VALUE_CC = 0x70
RING_MODE_CC = 0x78
RING_MODE_BAND = 0x00
RING_MAX = 11

# LCD lines: 1 = left top, 2 = right top, 3 = left bottom, 4 = right bottom (page 21).
LCD_COLUMNS = 72
LCD_LINES = 4
FIELD_WIDTH = LCD_COLUMNS // CONTROLS_PER_GROUP
LCD_CLEAR_ALL = (0x02, 0x01)


def sysex(*payload):
    return (*SYSEX_ID, *SYSEX_VERSION, ABLETON_TEMPLATE, 0x00, *payload)


def online_message(online):
    return sysex(CMD_ONLINE, int(online))


def parse_online(data):
    """True or False if the SL reports that it loaded or left the Ableton template, else None."""
    data = tuple(data)
    if len(data) != 11 or data[:5] != SYSEX_ID:
        return None
    # data[5:7] is the version, which may differ between units.
    if data[7] != ABLETON_TEMPLATE or data[9] != CMD_ONLINE:
        return None
    return data[10] == 1


def lcd_text(column, line, text):
    """Move the cursor and write text (page 21 and 22). To be wrapped in lcd_message()."""
    return (0x01, column, line, 0x04, *text.encode("ascii"), 0x00)


def lcd_message(*commands):
    return sysex(CMD_LCD, *(byte for command in commands for byte in command))


def control_for_cc(cc):
    """Return (group, index) of the control that sends this CC, or None."""
    for group, first in CONTROL_CCS.items():
        if first <= cc < first + CONTROLS_PER_GROUP:
            return group, cc - first
    return None


def encoder_clicks(value):
    """Bit 6 is the direction, the rest the number of clicks (page 9)."""
    clicks = value & 0x3F
    return -clicks if value & 0x40 else clicks


def ring_level(value):
    """Scale 0-127 to the ring. Only zero turns all its LEDs off."""
    return 0 if not value else max(1, round(value * RING_MAX / 127))


class LcdDisplay:
    """Shows the names and values on the LCD and the encoder values on the LED rings.

    `send_sysex(data)` and `send_cc(cc, value)` send to the SL's port 2.
    """

    def __init__(self, send_sysex, send_cc):
        self.send_sysex = send_sysex
        self.send_cc = send_cc
        self.online = False
        self.fields_drawn = {}
        self.rings_drawn = {}

    def open(self):
        self.send_sysex(online_message(True))
        self.set_online(True)

    def set_online(self, online):
        """Forget what was drawn. The SL may have shown something else in the meantime."""
        self.online = online
        self.fields_drawn.clear()
        self.rings_drawn.clear()
        if online:
            self.send_sysex(lcd_message(LCD_CLEAR_ALL))
            for index in range(CONTROLS_PER_GROUP):
                self.send_cc(RING_MODE_CC + index, RING_MODE_BAND)

    def show(self, bridge):
        if not self.online:
            return
        for line, fields in enumerate(bridge.lines(), start=1):
            changed = []
            for index, text in enumerate(fields):
                if self.fields_drawn.get((line, index)) != text:
                    self.fields_drawn[line, index] = text
                    changed.append(lcd_text(index * FIELD_WIDTH, line, text))
            # One message per line keeps them short. The manual gives no maximum length.
            if changed:
                self.send_sysex(lcd_message(*changed))
        for index, value in enumerate(bridge.encoder_values()):
            level = ring_level(value)
            if self.rings_drawn.get(index) != level:
                self.rings_drawn[index] = level
                self.send_cc(RING_VALUE_CC + index, level)

    def close(self):
        if self.online:
            for index in range(CONTROLS_PER_GROUP):
                self.send_cc(RING_VALUE_CC + index, 0)
            self.send_sysex(online_message(False))
            self.online = False
