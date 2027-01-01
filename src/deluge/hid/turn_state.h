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

/// How far each encoder has been turned by hand, laid out as the HID SysEx "turns" message sends it.
/// The layout is a protocol, described in docs/dev/SysExProtocolNotes.md: change it only along with kVersion.
namespace HIDSysex::turns {

constexpr uint8_t kVersion = 1;

constexpr size_t kNumFunctionEncoders = 4; // Vertical, horizontal, tempo, select: in detents
constexpr size_t kNumModEncoders = 2;      // Lower gold, upper gold: in encoder edges
constexpr size_t kNumEncoders = kNumFunctionEncoders + kNumModEncoders;

constexpr size_t kCountersOffset = 1;
constexpr size_t kSize = kCountersOffset + kNumEncoders;
static_assert(kSize == 7);

/// What pack_8bit_to_7bit() makes of it: one extra byte for every 7
constexpr size_t kPackedSize = kSize + (kSize + 6) / 7;

using Payload = std::array<uint8_t, kSize>;

/// Running counters, which wrap around. They're counted where the turns are taken from the encoders, so automation,
/// which moves the same parameters, isn't in there. That's all the work there is while nobody's subscribed.
inline Payload counted{kVersion};

/// @param delta Negative to take back a turn that is going to be handled, and counted, again later
inline void add(size_t encoder, int32_t delta) {
	counted[kCountersOffset + encoder] += static_cast<uint8_t>(delta);
}

} // namespace HIDSysex::turns
