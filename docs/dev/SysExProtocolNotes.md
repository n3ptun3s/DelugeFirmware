# Page has been moved

This page has been moved to the [delugecommunity.com](https://delugecommunity.com) website:

https://delugecommunity.com/development/deluge/sysexprotocolnotes/

The section below is about an addition that isn't on the website.

## HID: mirroring the surface

The HID command (`02`) mirrors the display with subcommands `00` to `02`. Subcommand `03` does the same for the rest of
the front panel: pad colours, button LEDs and the gold knob indicators.

### Request

```
F0 00 21 7B 01 02 03 <mode> F7
```

| Mode | Meaning |
| ---- | ------- |
| `00` | Send everything once. Leaves a running subscription alone. |
| `02` | Subscribe for two seconds, sending on changes only. |
| `03` | Subscribe for two seconds, and send everything right away. |

Other modes are ignored. Start with `03`, then renew with `02` about once a second. The first `02` over a cable that
wasn't the last one to subscribe sends everything too. There is one subscription at a time: the latest request takes it
over.

While subscribed, the state is compared every 33 ms and sent if it changed, so at most about 30 times a second. Rounds
where the cable has less than 1024 bytes of send buffer free are skipped, and the change goes out in a later one. The DIN
ports never have that much free, so over those only mode `00` works. A single request is dropped, without a reply, if the
reply wouldn't fit in the send buffer.

### Reply

```
F0 00 21 7B 01 02 42 01 <payload> F7
```

The payload is always the whole state, never a delta. It is packed with `pack_8to7_rle()` (`src/deluge/util/pack.c`, the
packing the display uses), to 620 bytes at the very most. Unpacked, it is exactly 464 bytes:

| Byte | Content |
| ---- | ------- |
| 0 | Version, 1 |
| 1-432 | Pads, 3 bytes each (R, G, B). For y 0 to 7, bottom row first; within it x 0 to 17, where 16 and 17 are the sidebar. So pad x, y is at `1 + (x + y * 18) * 3`. |
| 433-440 | Playhead column for each y, 255 for none |
| 441-448 | Playhead colour for each y: 0 normal, 1 muted (bytes 460-462), 2 red |
| 449 | Column of a second playhead that is the full height of the grid, 255 for none |
| 450 | Playhead mode: 0 off, 1 fast, 2 slow |
| 451-455 | Button LEDs. LED i = x + y * 9 is bit `i & 7` of byte `451 + (i >> 3)`. |
| 456, 457 | Level of gold knob indicators 0 and 1, out of 128 |
| 458 | Bit 0 and 1: indicator 0 and 1 is bipolar |
| 459 | 0, reserved |
| 460-462 | The colour set for muted, R, G, B |
| 463 | 0, reserved |

The pad colours are what goes to the LEDs, so greyed out areas and, in slow mode, the playhead are already in them. In
fast mode the playhead isn't: the hardware flashes those pads by itself, and a client has to do the same from bytes
433-449. The same goes for other pads that are flashed briefly, which the message doesn't report at all. Blinking button
LEDs are sent as they are at that moment.

## HID: pad and button presses

Subcommand `04` reports which pads and buttons are pressed. It's a message of its own, so that clients of the surface
keep working as they are, and one that only wants the presses needn't take the whole surface.

```
F0 00 21 7B 01 02 04 <mode> F7
```

The modes are those of the surface, and the subscription is separate from it: `00` once, `02` subscribe or renew, `03`
subscribe and send right away. While subscribed, a message goes out at most every 33 ms, and only on changes.

```
F0 00 21 7B 01 02 43 01 <payload> F7
```

The payload is packed with `pack_8bit_to_7bit()`, to 28 bytes. Unpacked, it is exactly 24 bytes:

| Byte | Content |
| ---- | ------- |
| 0 | Version, 1 |
| 1-18 | Pads. Pad i = x + y * 18 is bit `i & 7` of byte `1 + (i >> 3)`. Bottom row first, x 16 and 17 are the sidebar. |
| 19-23 | Buttons. Button i = x + y * 9 is bit `i & 7` of byte `19 + (i >> 3)`, numbered like the button LEDs. Encoders that can be pressed are in there too. |

A tap shorter than 33 ms is still reported as pressed in the next message, and as released in the one after. Turning an
encoder isn't reported here, see below. Firmware without this subcommand doesn't reply.

## HID: encoder turns

Subcommand `05` reports how far the encoders have been turned by hand. The levels in the surface message also move with
automation, and when another clip or parameter is selected, so they can't tell who turned the knob.

```
F0 00 21 7B 01 02 05 <mode> F7
```

The modes are those of the surface, and the subscription is separate from it: `00` once, `02` subscribe or renew, `03`
subscribe and send right away. While subscribed, a message goes out at most every 33 ms, and only on changes.

```
F0 00 21 7B 01 02 44 01 <payload> F7
```

The payload is packed with `pack_8bit_to_7bit()`, to 8 bytes. Unpacked, it is exactly 7 bytes:

| Byte | Content |
| ---- | ------- |
| 0 | Version, 1 |
| 1-4 | Black encoders, in detents: vertical (scroll up/down), horizontal (scroll left/right), tempo, select |
| 5-6 | Gold knobs, in encoder edges: lower, upper |

The counters run on and wrap around at 256, so a client takes the difference to the previous message as a signed byte, and
a lost message does no harm. The first one is only a starting point. The counters don't start over with a subscription.
Firmware without this subcommand doesn't reply.
