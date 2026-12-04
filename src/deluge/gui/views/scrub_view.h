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
#include "model/sync.h"

class AudioClip;
class MIDICable;

/// mlr-style performance grid over the song's clips (shift + keyboard in song view).
/// Each row is one session clip, cut into 16 steps. Nothing is buffered here: audio clips keep streaming from the
/// card as usual and instrument clips keep playing their notes, the view only moves their playheads.
///
/// Layout, top to bottom:
///   row 7    cols 0-7 sequences of recorded cuts | col 8 resample to a loop, as long as the LENGTH page says
///            of the clip picked | page CUT | SPEED
///   rows 6-1 six clips (vertical encoder picks one, round all clips): CUT page = 16 cut positions (double tap one to
///   loop it, hold one
///            and press another to loop the range, backwards for audio if the second lies left of the first),
///            SPEED page = reverse (col 0, audio only), intervals -24..+24 semitones (cols 2-12)
///   row 0    cols 0-7 FX macros: a tap latches, holding is momentary. Shift + pad adds it to the drop chain
///            cols 8-15 drop builder, while held: beat repeat 1/4-1/32 | auto build | random all | stutter x 2
///   sidebar  resync to song, bottom = all clips | launch / stop, shift = instantly, bottom = trance gate
///            top two = master output level, left and right
///
/// The drop chain comes in with a beat repeat, fades in over an auto build, and is gone on the tick of the drop.
///
/// Shift + a row puts that clip in the drop lane or takes it out again; the vertical encoder picks the clip for the
/// menus and gold encoders, a press on it hands them to the master and shift + press empties the drop lane. Keyboard
/// swaps the pads for the whole performance FX grid. Scale turns the display's menu pages back and cross screen
/// forward: 1 = quantise and sequence length, 2 = random mode of the clip last pressed, 3 = what the FX macros act on,
/// 4 = trance gate, 5 = auto fill, 6 = values of the FX macro last pressed, 7 = its LFO, 8 = step, retrigger rate,
/// pitch range and reverse chance of random, 9 = retrigger ramp, pitch in key and lock length. The synth, kit, MIDI and
/// CV buttons pick the page's columns, left to right, and the select encoder changes the one picked.
///
/// Random rolls each step of the clip: a jump to another step (SHUF), repeating the step's start (RTRG), a pitch
/// (PTCH) and for audio playing it backwards (REV), each with its own chance. A lock plays back the rolls of the last
/// bars.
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

	/// Ends the drop chain. Called on the tick of the drop, as the screen would be too late for it.
	/// A macro played from a learned MIDI command rather than its pad. Strictly momentary, unlike the pad.
	void fxMacroFromMidi(int32_t macro, bool on);
	/// A note on the learned channel as a cut cell of the chosen track. Returns whether it was one of the
	/// sixteen, and so whether the note is used up.
	bool cutFromMidi(MIDICable& cable, int32_t channel, int32_t note, int32_t velocity, bool on);
	void chainDrop();

	/// Moves the params of the FX macros with an LFO on the master. Called for each block of audio.
	void renderMasterLfo();

private:
	static constexpr int32_t kNumRows = 6;
	enum class Page : uint8_t { CUT, SPEED };
	enum class Quantize : uint8_t { OFF, SIXTEENTH, EIGHTH, QUARTER, BAR, NUM };
	enum class MenuItem : uint8_t { QUANTIZE, SEQUENCE_LENGTH };
	enum class RandomItem : uint8_t { MODE, CHANCE, RETRIG, PITCH };
	enum class GateItem : uint8_t { RATE, PATTERN };
	/// In the order of the menu's columns, which puts each under the button of the same name
	enum class FxTarget : uint8_t { SYNTH, KIT, AUDIO, MASTER, NUM };
	/// A param value, or with kUndoModFx a mod FX type, to put back when a macro ends, and the value it went to. A null
	/// clip means the song.
	struct FxUndo {
		Clip* clip;
		int16_t param;
		uint8_t macro;
		bool patched;
		int32_t value;
		int32_t target;
	};
	static constexpr int32_t kMaxFxUndo = 96;
	static constexpr int16_t kUndoModFx = -1;
	/// The song or clip delay's sync type and level, which the dub delay macro brings along
	static constexpr int16_t kUndoDelaySync = -2;
	static constexpr int32_t kChainGateBit = 8;

	[[nodiscard]] Clip* clipForRow(int32_t row) const;
	[[nodiscard]] bool isNewClipRow(int32_t row) const;
	void newClipRow();
	void deleteHeldClip();
	[[nodiscard]] int32_t numClips() const;
	void cutGesture(int32_t row, int32_t step, bool on);
	void levelFromVelocity(Clip& clip, int32_t velocity);
	void restoreLevel(Clip& clip);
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
	void pickFx(int32_t macro);
	void sendFxMidi(int32_t macro, bool on);
	void fxRetarget(int32_t macro, int32_t index);
	void changeFill(int32_t offset);
	void changeFxValue(int32_t offset);
	void changeLfo(int32_t offset);
	void changeRandom(int32_t offset);
	void changeDelaySync(int32_t offset);
	void changeRepeatSync(int32_t offset);
	void changeLength(int32_t offset);
	[[nodiscard]] SyncLevel repeatSyncLevel(int32_t index) const;
	[[nodiscard]] SyncType repeatSyncType(int32_t index) const;
	void repeatRateName(int32_t index, StringBuf& buffer) const;
	static int32_t barLadderStep(int32_t bars, int32_t offset);
	void toggleClipRandom(Clip& clip);
	void lockPad();
	void chainPad(int32_t bit);
	void chainStart(bool ramp);
	void rampChain();
	void setGate(bool on);
	void gatePad(bool on);
	[[nodiscard]] Clip* scrubRecordingClip() const;
	[[nodiscard]] AudioClip* startScrubRecording();
	void resamplePad();
	void loopPad();
	void abortScrubRecording(Clip& clip);
	[[nodiscard]] bool fxCovers(Clip const& clip) const;
	[[nodiscard]] Clip* dropClip(int32_t index) const;
	[[nodiscard]] bool dropLanePlaying() const;
	void shufflePad(bool on);
	void dropPad(int32_t x, bool on);
	[[nodiscard]] uint32_t repeatTicks(int32_t index) const;
	[[nodiscard]] int64_t fixedSeqTicks() const;
	void setRepeat(uint32_t rate, bool soon);
	void settleDrop();
	void releaseDrop();
	void startAutoBuild();
	void advanceAutoBuild();
	void stutterPad(int32_t x, bool on);
	void exitView();
	void showMenuLeds(bool on);
	void showColumnLeds(bool on);
	void pickMenuColumn(int32_t column);
	void updateTickSquares();
	void renderRandomPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderRandomMorePage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderDicePage(deluge::hid::display::oled_canvas::Canvas& canvas);
	/// At the right of the title line, or of line y
	static void drawPageNumber(deluge::hid::display::oled_canvas::Canvas& canvas, int32_t page, int32_t y = -1);
	void renderFxTargetPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderGatePage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderDelaySyncPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderRepeatPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderLengthPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderColumns(deluge::hid::display::oled_canvas::Canvas& canvas, char const* title, int32_t pageNumber,
	                   char const* const* values, char const* const* labels, int32_t selected, int32_t numColumns = 3);
	void renderFillPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderFxPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void renderLfoPage(deluge::hid::display::oled_canvas::Canvas& canvas);
	void pickEncoderClip(int32_t row);
	void pickMaster();
	void emptyDropLane();
	void selectClip(int32_t row);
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
	uint16_t fxChain = 0;     // What goes on in a drop: macros, kChainGateBit
	uint16_t chainOn = 0;     // What a drop has switched on, and so will switch off
	uint16_t chainRamped = 0; // Those of them fading in
	int64_t chainRampStart = 0;
	bool gateOn = false;
	bool gateLatched = false;
	uint32_t gatePressTime = 0;
	uint8_t gateRate = 1;
	uint8_t gatePatternIndex = 0;
	GateItem gateItem = GateItem::RATE;
	uint8_t fillItem = 0;
	uint8_t fxEdit = 0; // Macro last pressed, which menu pages 6 and 7 are about
	uint8_t fxItem = 0;
	uint8_t lfoItem = 0;
	uint8_t rndItem = 0;     // Column of menu page 8
	uint8_t diceItem = 0;    // Column of menu page 9
	uint8_t dlyItem = 0;     // Column of menu page 10
	int32_t lfoHold[8] = {}; // Sample and hold: the value, and the cycle it's for
	int64_t lfoCycle[8] = {};
	FxUndo fxUndo[kMaxFxUndo];
	int32_t numFxUndo = 0;
	uint8_t repeatsHeld = 0;   // Beat repeat pads, one bit each
	int8_t repeatNow = -1;     // The one playing
	uint8_t repeatLatched = 0; // Those left on by a quick tap, as the FX macros do
	uint32_t repeatPressTime[4] = {};
	// Shift on a repeat pad: the chosen track alone rather than every playing clip. Set by the first pad of a press
	// and held until they're all let go of, so a second pad can't change the target under a running repeat.
	bool repeatTrackOnly = false;
	bool lockHeld = false; // A shift press on the random pad, so that its release isn't read as a drop release
	bool randomAllHeld = false;
	bool shuffleHeld = false;   // Top row: every clip jumps to the same place each step
	bool loopRecording = false; // Which of the two red pads started the recording that is running
	int8_t heldRow = -1;        // Clip row being held, which save deletes the clip of
	int8_t autoStage = -1;      // Stage of the auto build, -1 = not running
	int64_t autoStageEnd = 0;
	int8_t stutterHeld = -1;   // Drop row column holding stutter
	int32_t stutterReturn = 0; // What the stutter rate param goes back to, when the layout has no column for it
	uint8_t menuPage = 1;
	MenuItem menuItem = MenuItem::QUANTIZE;
	RandomItem randomItem = RandomItem::MODE;
	uint8_t slotEdit = 0;  // The automation the LENGTH page is about: the slot pad last pressed
	uint8_t lenItem = 0;   // Column of the LENGTH page
	uint8_t rptItem = 0;   // Column of the REPEAT page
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
