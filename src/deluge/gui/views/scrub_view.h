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
///            SPEED page (audio only) = reverse (col 0), intervals -24..+24 semitones (cols 2-12)
///   row 0    cols 0-7 FX macros: momentary, a long press latches
///            cols 8-15 drop builder, while held: beat repeat 1/4-1/32 | auto build | random all | stutter x 2
///   sidebar  resync to song, bottom = all clips | launch / stop, shift = instantly
///            top two = master output level, left and right
///
/// Shift + a row picks that clip for the gold encoders. Keyboard swaps the pads for the whole performance FX grid.
/// Scale and cross screen cycle the display's menu pages: 1 = quantise and sequence length, 2 = random mode of the
/// clip last pressed, 3 = what the FX macros act on. Pressing the select encoder swaps which of the page's settings
/// it changes.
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
	enum class FxTarget : uint8_t { MASTER, AUDIO, SYNTH, KIT, NUM };
	/// A param value, or with kUndoModFx a mod FX type, to put back when a macro ends. A null clip means the song.
	struct FxUndo {
		Clip* clip;
		int16_t param;
		uint8_t macro;
		bool patched;
		int32_t value;
	};
	static constexpr int32_t kMaxFxUndo = 96;
	static constexpr int16_t kUndoModFx = -1;

	[[nodiscard]] Clip* clipForRow(int32_t row) const;
	[[nodiscard]] int32_t numClips() const;
	void trackRowPress(int32_t row, int32_t x, bool on);
	void cut(Clip& clip, int32_t step);
	void loop(Clip& clip, int32_t from, int32_t to);
	void resync(Clip& clip);
	void resyncClip(Clip& clip);
	void fxPad(int32_t x, int32_t y, bool on);
	void fxMacroPad(int32_t macro, bool on);
	void fxMacroOn(int32_t macro);
	void fxMacroOn(int32_t macro, Clip* clip);
	void fxMacroOff(int32_t macro);
	void releaseHeldFx();
	void releaseAllFx();
	[[nodiscard]] bool fxCovers(Clip const& clip) const;
	[[nodiscard]] Clip* dropClip(int32_t index) const;
	void dropPad(int32_t x, bool on);
	void setRepeat(uint32_t rate, bool soon);
	void settleDrop();
	void releaseDrop();
	void startAutoBuild();
	void advanceAutoBuild();
	void stutterPad(int32_t x, bool on);
	void exitView();
	void showMenuLeds(bool on);
	void renderRandomPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderFxTargetPage(deluge::hid::display::oled_canvas::Canvas& canvas);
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
	uint8_t masterNow[2] = {}; // Left, right: 0 = silent .. 8 = clipping
	Clip* encoderClip = nullptr;
	bool fxGrid = false;
	int8_t fxGridHeld[kDisplayWidth] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
	FxTarget fxTarget = FxTarget::MASTER;
	uint8_t fxOn = 0;      // Macros sounding, one bit each
	uint8_t fxLatched = 0; // Those that stay on after being let go of
	uint32_t fxPressTime[8] = {};
	FxUndo fxUndo[kMaxFxUndo];
	int32_t numFxUndo = 0;
	uint8_t repeatsHeld = 0; // Beat repeat pads, one bit each
	int8_t repeatNow = -1;   // The one playing
	bool randomAllHeld = false;
	int8_t autoStage = -1; // Stage of the auto build, -1 = not running
	int64_t autoStageEnd = 0;
	int8_t stutterHeld = -1; // Drop row column holding stutter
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
