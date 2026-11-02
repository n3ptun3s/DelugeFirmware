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

namespace scrub_break {

/// Which of a kit's rows sounds in place of the note's own one.
/// Complexity is the percent chance of proposing another row, and the row's anchor the percent chance of turning that
/// proposal down. A replacement is never the row itself, so complexity 100 with no anchors changes every note.
/// The rolls are 0 to 99, and pickRoll anything. isSlice says which rows may stand in.
template <typename IsSlice>
int32_t pickRow(int32_t natural, int32_t numRows, int32_t complexity, int32_t anchor, int32_t complexityRoll,
                int32_t anchorRoll, uint32_t pickRoll, IsSlice isSlice) {
	if (complexityRoll >= complexity || anchorRoll < anchor) {
		return natural;
	}
	int32_t numOthers = 0;
	for (int32_t i = 0; i < numRows; i++) {
		numOthers += i != natural && isSlice(i);
	}
	if (numOthers == 0) {
		return natural;
	}
	int32_t skip = static_cast<int32_t>(pickRoll % static_cast<uint32_t>(numOthers));
	for (int32_t i = 0; i < numRows; i++) {
		if (i != natural && isSlice(i) && skip-- == 0) {
			return i;
		}
	}
	return natural;
}

} // namespace scrub_break
