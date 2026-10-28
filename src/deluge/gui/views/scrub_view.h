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

#include "gui/ui/ui.h"

class AudioClip;

/// mlr-style performance grid over the song's audio clips (shift + keyboard in song view).
/// Each row is one session audio clip, cut into 16 steps. Nothing is buffered here: the clips keep streaming from
/// the card as usual, the view only moves their playheads.
///
/// Layout, top to bottom:
///   row 7    ... | page CUT | page SPEED
///   rows 6-1 six audio clips (vertical encoder scrolls): CUT page = 16 cut positions (hold one, press another
///            to loop), SPEED page = reverse (col 0), transpose -3..+3 octaves (cols 4-10)
///   row 0    clip select
///   sidebar  resync to song | launch / stop
class ScrubView final : public UI {
public:
	ScrubView() = default;

	bool opened() override;
	void focusRegained() override;
	ActionResult padAction(int32_t x, int32_t y, int32_t velocity) override;
	ActionResult buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) override;
	ActionResult horizontalEncoderAction(int32_t offset) override { return ActionResult::DEALT_WITH; }
	ActionResult verticalEncoderAction(int32_t offset, bool inCardRoutine) override;
	void selectEncoderAction(int8_t offset) override;
	void modEncoderAction(int32_t whichModEncoder, int32_t offset) override {}
	void modButtonAction(uint8_t whichButton, bool on) override {}
	void modEncoderButtonAction(uint8_t whichModEncoder, bool on) override {}
	void graphicsRoutine() override;
	bool renderMainPads(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
	                    uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth], bool drawUndefinedArea) override;
	bool renderSidebar(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
	                   uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth]) override;
	void renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) override;
	UIType getUIType() override { return UIType::SCRUB; }

	/// Swung tick at which a cut should land, by this view's quantise setting (also used for scrubbing in song view)
	[[nodiscard]] int64_t jumpTick() const;

private:
	static constexpr int32_t kNumRows = 6;
	enum class Page : uint8_t { CUT, SPEED };
	enum class Quantize : uint8_t { OFF, SIXTEENTH, EIGHTH, QUARTER, BAR, NUM };

	[[nodiscard]] AudioClip* clipForRow(int32_t row) const;
	[[nodiscard]] int32_t numAudioClips() const;
	void trackRowPress(int32_t row, int32_t x, bool on);
	void cut(AudioClip& clip, int32_t step);
	void loop(AudioClip& clip, int32_t first, int32_t last);
	void toggleReverse(AudioClip& clip);
	void setOctave(AudioClip& clip, int32_t octave);
	void refreshDisplay();
	[[nodiscard]] uint32_t padSignature() const;
	[[nodiscard]] uint32_t displaySignature() const;

	Page page = Page::CUT;
	Quantize quantize = Quantize::SIXTEENTH;
	int32_t scroll = 0;
	int32_t selectedRow = 0;
	int8_t heldStep[kNumRows] = {-1, -1, -1, -1, -1, -1};
	uint32_t lastPadSignature = 0;
	uint32_t lastDisplaySignature = 0;
};

extern ScrubView scrubView;
