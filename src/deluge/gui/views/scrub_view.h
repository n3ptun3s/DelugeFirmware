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
#include "model/clip/clip.h"

class AudioClip;

/// mlr-style performance grid over the song's clips (shift + keyboard in song view).
/// Each row is one session clip, cut into 16 steps. Nothing is buffered here: audio clips keep streaming from the
/// card as usual and instrument clips keep playing their notes, the view only moves their playheads.
///
/// Layout, top to bottom:
///   row 7    cols 0-7 sequences of recorded cuts | page CUT | page SPEED
///   rows 6-1 six clips (vertical encoder scrolls): CUT page = 16 cut positions (double tap one to loop it, hold one
///            and press another to loop the range, backwards for audio if the second lies left of the first),
///            SPEED page (audio only) = reverse (col 0), transpose -3..+3 octaves (cols 4-10)
///   row 0    performance FX, one per pad: momentary, a long press latches
///   sidebar  resync to song, bottom = all clips | launch / stop, shift = instantly, top = master output level
///
/// Shift + a row picks that clip for the gold encoders. Keyboard swaps the pads for the whole performance FX grid.
/// Scale and cross screen swap the display's menu pages: 1 = quantise and sequence length, 2 = random mode of the
/// clip last pressed. Pressing the select encoder swaps which of the page's settings it changes.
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
	enum class MenuItem : uint8_t { QUANTIZE, SEQUENCE_LENGTH };
	enum class RandomItem : uint8_t { MODE, CHANCE };
	enum class SequenceLength : uint8_t { BARS, FREE };

	[[nodiscard]] Clip* clipForRow(int32_t row) const;
	[[nodiscard]] int32_t numClips() const;
	void trackRowPress(int32_t row, int32_t x, bool on);
	void cut(Clip& clip, int32_t step);
	void loop(Clip& clip, int32_t from, int32_t to);
	void resync(Clip& clip);
	void fxPad(int32_t x, int32_t y, bool on);
	void exitView();
	void showMenuLeds(bool on);
	void renderRandomPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void pickEncoderClip(int32_t row);
	void slotPress(int32_t slotIndex, bool on);
	void clearSlot(int32_t slotIndex);
	void finishRecording();
	void endRecording();
	void captureEvent(Clip& clip, ScrubEventKind kind, int32_t a, int32_t b, int64_t atTick);
	void refreshDisplay();
	[[nodiscard]] uint32_t padSignature() const;
	[[nodiscard]] uint32_t displaySignature() const;

	Page page = Page::CUT;
	Quantize quantize = Quantize::SIXTEENTH;
	int32_t scroll = 0;
	int32_t selectedRow = 0;
	int8_t heldStep[kNumRows] = {-1, -1, -1, -1, -1, -1};
	int8_t lastTapStep[kNumRows] = {-1, -1, -1, -1, -1, -1};
	uint32_t lastTapTime[kNumRows] = {};
	uint8_t masterNow = 0; // 0 = silent .. 8 = clipping
	Clip* encoderClip = nullptr;
	bool fxGrid = false;
	uint8_t menuPage = 1;
	MenuItem menuItem = MenuItem::QUANTIZE;
	RandomItem randomItem = RandomItem::MODE;
	SequenceLength sequenceLength = SequenceLength::BARS;
	int8_t armedSlot = -1; // Starts recording on the next cut
	int8_t recordingSlot = -1;
	int8_t heldSlot = -1;
	bool heldSlotUsed = false; // Whether releasing the held slot should leave it be
	int64_t recordStart = 0;   // Swung tick of the first cut
	int64_t recordLastTick = 0;
	uint32_t lastPadSignature = 0;
	uint32_t lastDisplaySignature = 0;
};

extern ScrubView scrubView;
