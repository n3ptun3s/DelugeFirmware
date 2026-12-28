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

#include "gui/colour/rgb.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

/// The state of the pads, button LEDs and gold knob indicators, laid out as the HID SysEx "surface" message sends it.
/// The layout is a protocol, described in docs/dev/SysExProtocolNotes.md: change it only along with kVersion.
namespace HIDSysex::surface {

constexpr uint8_t kVersion = 1;

constexpr size_t kNumRows = 8;
constexpr size_t kNumCols = 18; // Main grid and sidebar
constexpr size_t kNumLEDs = 36;
constexpr size_t kNumKnobs = 2;

constexpr size_t kPadsOffset = 1;
constexpr size_t kCursorSquaresOffset = kPadsOffset + kNumRows * kNumCols * 3;
constexpr size_t kCursorColoursOffset = kCursorSquaresOffset + kNumRows;
constexpr size_t kCursorExtraColumnOffset = kCursorColoursOffset + kNumRows;
constexpr size_t kCursorModeOffset = kCursorExtraColumnOffset + 1;
constexpr size_t kLEDsOffset = kCursorModeOffset + 1;
constexpr size_t kKnobLevelsOffset = kLEDsOffset + (kNumLEDs + 7) / 8;
constexpr size_t kKnobBipolarOffset = kKnobLevelsOffset + kNumKnobs;
constexpr size_t kMutedColourOffset = kKnobBipolarOffset + 2; // One reserved byte before it
constexpr size_t kSize = kMutedColourOffset + 3 + 1;          // One reserved byte after it

static_assert(kCursorSquaresOffset == 433 && kLEDsOffset == 451 && kKnobLevelsOffset == 456);
static_assert(kMutedColourOffset == 460 && kSize == 464);

/// The worst case for pack_8to7_rle() is a lone byte followed by a run of two, which takes 4 bytes for 3
constexpr size_t kMaxPackedSize = (kSize * 4 + 2) / 3 + 1;

/// As sent, which is not how the setting numbers them
enum class CursorMode : uint8_t { OFF = 0, FAST = 1, SLOW = 2 };

using Payload = std::array<uint8_t, kSize>;

/// Everything but the pads
struct State {
	std::span<const uint8_t, kNumRows> cursorSquares; ///< Column of the playhead for each row, 255 for none
	std::span<const uint8_t, kNumRows> cursorColours;
	uint8_t cursorExtraColumn;
	CursorMode cursorMode;
	std::span<const bool, kNumLEDs> leds;
	std::span<const uint8_t, kNumKnobs> knobLevels;
	std::span<const bool, kNumKnobs> knobBipolar;
	RGB mutedColour;
};

/// @param padColour called as padColour(x, y), returns the RGB to show there
template <typename PadColour>
void write(Payload& out, State const& state, PadColour padColour) {
	out.fill(0);
	out[0] = kVersion;

	uint8_t* pos = &out[kPadsOffset];
	for (size_t y = 0; y < kNumRows; y++) {
		for (size_t x = 0; x < kNumCols; x++) {
			RGB const colour = padColour(x, y);
			*pos++ = colour.r;
			*pos++ = colour.g;
			*pos++ = colour.b;
		}
	}

	std::ranges::copy(state.cursorSquares, &out[kCursorSquaresOffset]);
	std::ranges::copy(state.cursorColours, &out[kCursorColoursOffset]);
	out[kCursorExtraColumnOffset] = state.cursorExtraColumn;
	out[kCursorModeOffset] = static_cast<uint8_t>(state.cursorMode);

	for (size_t i = 0; i < kNumLEDs; i++) {
		out[kLEDsOffset + (i >> 3)] |= static_cast<uint8_t>(state.leds[i]) << (i & 7);
	}

	for (size_t i = 0; i < kNumKnobs; i++) {
		out[kKnobLevelsOffset + i] = state.knobLevels[i];
		out[kKnobBipolarOffset] |= static_cast<uint8_t>(state.knobBipolar[i]) << i;
	}

	out[kMutedColourOffset] = state.mutedColour.r;
	out[kMutedColourOffset + 1] = state.mutedColour.g;
	out[kMutedColourOffset + 2] = state.mutedColour.b;
}

} // namespace HIDSysex::surface
