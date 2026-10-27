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
#include "processing/mlre/mlre_engine.h"

/// Grid UI for the mlre tape engine, opened on top of song view (shift + keyboard).
///
/// Layout, top to bottom:
///   row 7    patterns 1-4 | recalls 1-4 | ... | page CUT | page SPEED
///   rows 6-1 tracks 1-6: CUT page = 16 cut positions (hold one, press another to loop),
///            SPEED page = reverse (col 0), octave -3..+3 (cols 4-10)
///   row 0    track select 1-6
///   sidebar  rec / overdub (shift: clear track) | play / stop
class MlreView final : public UI {
public:
	MlreView() = default;

	bool opened() override;
	void focusRegained() override;
	ActionResult padAction(int32_t x, int32_t y, int32_t velocity) override;
	ActionResult buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) override;
	ActionResult horizontalEncoderAction(int32_t offset) override;
	ActionResult verticalEncoderAction(int32_t offset, bool inCardRoutine) override;
	void selectEncoderAction(int8_t offset) override;
	void modEncoderAction(int32_t whichModEncoder, int32_t offset) override;
	void modButtonAction(uint8_t whichButton, bool on) override {}
	void modEncoderButtonAction(uint8_t whichModEncoder, bool on) override {}
	void graphicsRoutine() override;
	bool renderMainPads(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
	                    uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth], bool drawUndefinedArea) override;
	bool renderSidebar(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
	                   uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth]) override;
	void renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) override;
	UIType getUIType() override { return UIType::MLRE; }

private:
	enum class Page : uint8_t { CUT, SPEED };
	enum class Param : uint8_t { FEEDBACK, LENGTH, LEVEL, PAN, CUTOFF, INPUT, QUANTIZE, NUM };

	void trackRowPress(int32_t track, int32_t x, bool on);
	void editParam(Param param, int32_t offset);
	void formatParam(char* buffer, size_t size, bool shortForm) const;
	void refreshDisplay();
	void selectTrack(int32_t track);
	[[nodiscard]] uint32_t padSignature() const;
	[[nodiscard]] uint32_t displaySignature() const;

	Page page = Page::CUT;
	Param param = Param::FEEDBACK;
	int32_t selectedTrack = 0;
	int8_t heldStep[deluge::mlre::kNumTracks] = {-1, -1, -1, -1, -1, -1};
	uint32_t lastPadSignature = 0;
	uint32_t lastDisplaySignature = 0;
};

extern MlreView mlreView;
