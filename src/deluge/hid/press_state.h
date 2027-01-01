/*
 * Copyright © 2026 Synthstrom Audible Limited
 *
 * This file is part of The Synthstrom Audible Deluge Firmware.
 *
 * The Synthstrom Audible Deluge Firmware is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software Foundation,
 * either version 3 of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;
 * without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with this program.
 * If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/// Which pads and buttons are pressed, laid out as the HID SysEx "presses" message sends it.
/// The layout is a protocol, described in docs/dev/SysExProtocolNotes.md: change it only along with kVersion.
namespace HIDSysex::presses {

constexpr uint8_t kVersion = 1;

constexpr size_t kNumPadRows = 8;
constexpr size_t kNumPadCols = 18; // Main grid and sidebar
constexpr size_t kNumButtonRows = 4;
constexpr size_t kNumButtonCols = 9;

constexpr size_t kPadsOffset = 1;
constexpr size_t kButtonsOffset = kPadsOffset + kNumPadRows * kNumPadCols / 8;
constexpr size_t kSize = kButtonsOffset + (kNumButtonRows * kNumButtonCols + 7) / 8;
static_assert(kButtonsOffset == 19 && kSize == 24);

/// What pack_8bit_to_7bit() makes of it: one extra byte for every 7
constexpr size_t kPackedSize = kSize + (kSize + 6) / 7;

using Payload = std::array<uint8_t, kSize>;

inline void setPad(Payload& out, size_t x, size_t y) {
	size_t const i = x + y * kNumPadCols;
	out[kPadsOffset + (i >> 3)] |= 1 << (i & 7);
}

/// Numbered like the button LEDs of the "surface" message. There's a further column of "fake" buttons, which is ignored
inline void setButton(Payload& out, size_t x, size_t y) {
	if (x < kNumButtonCols && y < kNumButtonRows) {
		size_t const i = x + y * kNumButtonCols;
		out[kButtonsOffset + (i >> 3)] |= 1 << (i & 7);
	}
}

/// Everything pressed since the last message went out, so that taps shorter than the interval between messages aren't
/// lost. Set from the pad and button actions, which is all the work there is while nobody's subscribed.
inline Payload latched{};

/// @param isPadDown, isButtonDown called as (x, y)
template <typename IsPadDown, typename IsButtonDown>
void write(Payload& out, Payload const& latch, IsPadDown isPadDown, IsButtonDown isButtonDown) {
	out = latch;
	out[0] = kVersion;
	for (size_t y = 0; y < kNumPadRows; y++) {
		for (size_t x = 0; x < kNumPadCols; x++) {
			if (isPadDown(x, y)) {
				setPad(out, x, y);
			}
		}
	}
	for (size_t y = 0; y < kNumButtonRows; y++) {
		for (size_t x = 0; x < kNumButtonCols; x++) {
			if (isButtonDown(x, y)) {
				setButton(out, x, y);
			}
		}
	}
}

} // namespace HIDSysex::presses
