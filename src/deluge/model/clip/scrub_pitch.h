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

#include <cstdint>

/// Random pitch of the scrub view that stays in the song's key. Kept free of the song so it can be tested on its own.
namespace scrub_pitch {

/// Number of notes in a scale, given as 12 bits of semitones above the root
[[nodiscard]] inline int32_t scaleSize(uint16_t scaleBits) {
	int32_t count = 0;
	for (int32_t i = 0; i < 12; i++) {
		count += (scaleBits >> i) & 1;
	}
	return count;
}

/// Moves a note by a number of degrees of the scale. A note off the scale moves with the degree below it and stays
/// as far off it.
[[nodiscard]] inline int32_t shiftInKey(int32_t note, int32_t steps, uint16_t scaleBits, int32_t root) {
	int8_t degrees[12];
	int32_t count = 0;
	for (int32_t i = 0; i < 12; i++) {
		if ((scaleBits >> i) & 1) {
			degrees[count++] = static_cast<int8_t>(i);
		}
	}
	if (steps == 0 || count == 0) {
		return note;
	}
	int32_t const relative = note - root;
	int32_t const octave = relative >= 0 ? relative / 12 : -((11 - relative) / 12);
	int32_t const within = relative - octave * 12;
	int32_t degree = 0;
	for (int32_t i = 0; i < count && degrees[i] <= within; i++) {
		degree = i;
	}
	int32_t const offScale = within - degrees[degree];
	int32_t const target = degree + steps;
	int32_t const targetOctave = target >= 0 ? target / count : -((count - 1 - target) / count);
	return root + (octave + targetOctave) * 12 + degrees[target - targetOctave * count] + offScale;
}

/// Semitones up from the root that a scale has, and so make an interval in key, for transposing a whole clip
[[nodiscard]] inline bool intervalInKey(int32_t semitones, uint16_t scaleBits) {
	return (scaleBits >> (((semitones % 12) + 12) % 12)) & 1;
}

} // namespace scrub_pitch
