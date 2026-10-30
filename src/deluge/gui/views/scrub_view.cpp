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

#include "gui/views/scrub_view.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "gui/colour/palette.h"
#include "gui/views/performance_view.h"
#include "gui/views/view.h"
#include "hid/buttons.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "hid/led/indicator_leds.h"
#include "lib/printf.h" // The firmware's snprintf - newlib's pulls in file I/O stubs that don't exist here
#include "model/clip/audio_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/sample/sample.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "util/exceptions.h"
#include <algorithm>
#include <climits>

namespace colours = deluge::gui::colours;

ScrubView scrubView{};

namespace {

constexpr int32_t kSteps = kDisplayWidth;
constexpr int32_t kControlRow = kDisplayHeight - 1;
constexpr int32_t kFxRow = 0;
constexpr int32_t kResetAllRow = 0;
constexpr int32_t kLevelRow = kDisplayHeight - 1;
// Row of the performance FX grid each pad of the FX row plays. Not the top one throughout, as a filter does nothing
// wide open: LPF, LPF res, HPF, HPF res, bass, treble, reverb, delay, delay rate, mod rate, depth, feedback, offset,
// sample rate reduction, bitcrush, stutter.
constexpr uint8_t kFxRowStrength[kDisplayWidth] = {2, 5, 5, 5, 6, 6, 5, 4, 4, 5, 6, 5, 5, 5, 5, 3};
constexpr uint32_t kDoubleTapSamples = kSampleRate * 3 / 10;
constexpr int32_t kCutPageColumn = 14;
constexpr int32_t kSpeedPageColumn = 15;
constexpr int32_t kReverseColumn = 0;
constexpr int32_t kOctaveColumn = 7; // Column for no transpose; octaves -3..+3 sit either side of it
constexpr int32_t kMinOctave = -3;
constexpr int32_t kMaxOctave = 3;
constexpr int32_t kResyncColumn = kDisplayWidth;
constexpr int32_t kLaunchColumn = kDisplayWidth + 1;

// Row 1 of the view sits at the top, just under the control row.
[[nodiscard]] constexpr int32_t rowForY(int32_t y) {
	return (y >= 1 && y <= 6) ? 6 - y : -1;
}

[[nodiscard]] bool blinkOn() {
	return (AudioEngine::audioSampleTimer / (kSampleRate / 4)) & 1;
}

[[nodiscard]] AudioClip* asAudio(Clip* clip) {
	return (clip != nullptr && clip->type == ClipType::AUDIO) ? static_cast<AudioClip*>(clip) : nullptr;
}

[[nodiscard]] bool soundReversed(Clip const& clip) {
	return clip.type == ClipType::AUDIO && static_cast<AudioClip const&>(clip).sampleControls.reversed;
}

[[nodiscard]] RGB clipColour(Clip* clip) {
	AudioClip* audioClip = asAudio(clip);
	return audioClip != nullptr ? audioClip->getColour() : RGB::fromHue(clip->colourOffset * -8 / 3);
}

[[nodiscard]] bool isPlaying(Clip const& clip) {
	return playbackHandler.isEitherClockActive() && currentSong->isClipActive(&clip);
}

[[nodiscard]] bool scrubbable(Clip const& clip) {
	if (clip.loopLength < kSteps) {
		return false;
	}
	if (clip.type != ClipType::AUDIO) {
		return true;
	}
	auto const& audioClip = static_cast<AudioClip const&>(clip);
	return audioClip.sampleHolder.audioFile != nullptr
	       && !static_cast<Sample*>(audioClip.sampleHolder.audioFile)->unplayable;
}

// Clip position where step k begins, k = 0..16
[[nodiscard]] int32_t stepBoundary(Clip const& clip, int32_t k) {
	return static_cast<int32_t>(static_cast<int64_t>(clip.loopLength) * k / kSteps);
}

// Steps count through the sound, so when an audio sample plays reversed they run right to left through the Clip.
[[nodiscard]] int32_t posForStep(Clip const& clip, int32_t step) {
	return soundReversed(clip) ? clip.loopLength - stepBoundary(clip, step + 1) : stepBoundary(clip, step);
}

[[nodiscard]] int32_t stepForPos(Clip const& clip, int32_t pos) {
	int32_t const step = std::clamp<int32_t>(static_cast<int64_t>(pos) * kSteps / clip.loopLength, 0, kSteps - 1);
	return soundReversed(clip) ? kSteps - 1 - step : step;
}

[[nodiscard]] int32_t currentStep(Clip const& clip) {
	return stepForPos(clip, static_cast<int32_t>(clip.getLivePos() % static_cast<uint32_t>(clip.loopLength)));
}

[[nodiscard]] int32_t octaveOf(AudioClip const& clip) {
	return std::clamp<int32_t>(clip.sampleHolder.transpose / 12, kMinOctave, kMaxOctave);
}

// The loop as a step range, or false if there's none
[[nodiscard]] bool loopSteps(Clip const& clip, int32_t& first, int32_t& last) {
	if (clip.scrub.loopStart < 0 || clip.scrub.loopEnd <= clip.scrub.loopStart) {
		return false;
	}
	int32_t const a = stepForPos(clip, clip.scrub.loopStart);
	int32_t const b = stepForPos(clip, clip.scrub.loopEnd - 1);
	first = std::min(a, b);
	last = std::max(a, b);
	return true;
}

// Master output level on the scale of the song view VU meter: 0 = inaudible, 1-8 = its rows y0 (-30.8 dBFS) to y7
// (clipping), 4.4 dB each
[[nodiscard]] uint8_t levelSegment(float approxRMS) {
	float const dBFS = (approxRMS - 16.7f) * 4; // 16.7 = log(2^24), where clipping begins
	if (dBFS < -30.8f) {
		return 0;
	}
	return static_cast<uint8_t>(std::min<int32_t>(8, 1 + static_cast<int32_t>((dBFS + 30.8f) / 4.4f)));
}

[[nodiscard]] RGB levelColour(uint8_t segment) {
	return segment >= 8   ? colours::red
	       : segment >= 6 ? colours::orange
	       : segment > 0  ? colours::green.dim(5 - segment)
	                      : colours::grey.dim(2);
}

[[nodiscard]] int64_t nowTick() {
	return playbackHandler.lastSwungTickActioned + playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick();
}

} // namespace

bool ScrubView::opened() {
	encoderClip = nullptr;
	fxGrid = false;
	view.setActiveModControllableTimelineCounter(currentSong);
	performanceView.loadDefaultsIfNeeded();
	focusRegained();
	return true;
}

void ScrubView::focusRegained() {
	std::fill(std::begin(heldStep), std::end(heldStep), -1);
	std::fill(std::begin(lastTapStep), std::end(lastTapStep), -1);
	heldSlot = -1;
	endRecording();
	showMenuLeds(true);
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numClips() - kNumRows, 0));
	lastPadSignature = 0;
	lastDisplaySignature = 0;
	uiNeedsRendering(this);
	refreshDisplay();
}

// --- Clips -----------------------------------------------------------------------------------------------------

// Rows follow song view top to bottom, which is from the highest session index down.
Clip* ScrubView::clipForRow(int32_t row) const {
	int32_t const index = currentSong->sessionClips.getNumElements() - 1 - scroll - row;
	return index >= 0 ? currentSong->sessionClips.getClipAtIndex(index) : nullptr;
}

int32_t ScrubView::numClips() const {
	return currentSong->sessionClips.getNumElements();
}

// Swung tick of the next grid line. A press up to an eighth of a grid step late still counts for the line just
// gone, so the result can lie slightly in the past; the Clip then jumps ahead by the difference.
int64_t ScrubView::jumpTick() const {
	int64_t const now = nowTick();
	int64_t grid = 0;
	switch (quantize) {
	case Quantize::SIXTEENTH:
		grid = currentSong->getSixteenthNoteLength();
		break;
	case Quantize::EIGHTH:
		grid = currentSong->getSixteenthNoteLength() * 2;
		break;
	case Quantize::QUARTER:
		grid = currentSong->getQuarterNoteLength();
		break;
	case Quantize::BAR:
		grid = currentSong->getBarLength();
		break;
	default:
		break;
	}
	if (grid <= 0) {
		return now;
	}
	int64_t const sinceLine = now % grid;
	return sinceLine <= grid / 8 ? now - sinceLine : now - sinceLine + grid;
}

void ScrubView::cut(Clip& clip, int32_t step) {
	clip.scrub.loopStart = -1;
	clip.scrub.loopEnd = -1;
	int32_t const pos = posForStep(clip, step);
	int64_t const atTick = jumpTick();
	clip.scrubJump(pos, atTick);
	captureEvent(clip, ScrubEventKind::CUT, pos, 0, atTick);
}

// Pressing the end of the range before its start plays an audio clip's range backwards.
void ScrubView::loop(Clip& clip, int32_t from, int32_t to) {
	if (AudioClip* audioClip = asAudio(&clip); audioClip != nullptr && from != to) {
		audioClip->setReversedLive(to < from);
	}
	int32_t const first = std::min(from, to);
	int32_t const last = std::max(from, to);
	int32_t const start = std::min(posForStep(clip, first), posForStep(clip, last));
	int32_t const end = std::max(posForStep(clip, first), posForStep(clip, last)) + clip.loopLength / kSteps;
	int64_t const atTick = jumpTick();
	clip.setScrubLoop(start, std::min(end, clip.loopLength));
	clip.scrubJump(start, atTick);
	captureEvent(clip, ScrubEventKind::LOOP, start, std::min(end, clip.loopLength), atTick);
}

// --- Sequences -------------------------------------------------------------------------------------------------

// A cut goes into the sequence being recorded, or into a playing one whose pad is held down.
void ScrubView::captureEvent(Clip& clip, ScrubEventKind kind, int32_t a, int32_t b, int64_t atTick) {
	if (armedSlot >= 0) {
		recordingSlot = armedSlot;
		armedSlot = -1;
		recordStart = atTick;
		recordLastTick = atTick;
	}

	int32_t slotIndex = recordingSlot;
	int64_t tick = atTick - recordStart;
	if (slotIndex < 0) {
		if (heldSlot < 0 || !currentSong->scrubSlots[heldSlot].playing
		    || currentSong->scrubSlots[heldSlot].length <= 0) {
			return;
		}
		ScrubSlot const& slot = currentSong->scrubSlots[heldSlot];
		slotIndex = heldSlot;
		tick = ((atTick - slot.anchor) % slot.length + slot.length) % slot.length;
		heldSlotUsed = true;
	}

	if (clip.scrubEvents.size() >= Clip::kMaxScrubEvents) {
		display->displayPopup("FULL");
		return;
	}
	try {
		clip.scrubEvents.push_back(
		    ScrubEvent{static_cast<int32_t>(tick), a, b, static_cast<uint8_t>(slotIndex), kind, soundReversed(clip)});
	} catch (deluge::exception e) {
		display->displayPopup("FULL");
	}
}

void ScrubView::slotPress(int32_t slotIndex, bool on) {
	ScrubSlot& slot = currentSong->scrubSlots[slotIndex];

	if (!on) {
		if (heldSlot == slotIndex) {
			if (!heldSlotUsed) {
				slot.playing = false;
			}
			heldSlot = -1;
		}
		return;
	}

	heldSlot = static_cast<int8_t>(slotIndex);
	heldSlotUsed = false; // A playing sequence only stops on release, so it can be held to add to it

	if (recordingSlot == slotIndex) {
		finishRecording();
		heldSlotUsed = true;
	}
	else if (slot.length > 0) {
		if (!slot.playing) {
			slot.anchor = jumpTick();
			slot.playing = true;
			heldSlotUsed = true;
		}
	}
	else {
		heldSlotUsed = true;
		if (armedSlot == slotIndex) {
			armedSlot = -1;
		}
		else if (recordingSlot < 0 && playbackHandler.isEitherClockActive()) {
			armedSlot = static_cast<int8_t>(slotIndex);
		}
	}
}

void ScrubView::clearSlot(int32_t slotIndex) {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		std::erase_if(currentSong->sessionClips.getClipAtIndex(i)->scrubEvents,
		              [slotIndex](ScrubEvent const& event) { return event.slot == slotIndex; });
	}
	currentSong->scrubSlots[slotIndex] = ScrubSlot{};
	if (recordingSlot == slotIndex) {
		recordingSlot = -1;
	}
	if (armedSlot == slotIndex) {
		armedSlot = -1;
	}
}

// The sequence loops from its first cut, so it carries straight on from what was just played.
void ScrubView::finishRecording() {
	int64_t const end =
	    playbackHandler.isEitherClockActive() ? std::max(jumpTick(), recordLastTick + 1) : recordLastTick + 1;
	int64_t length = end - recordStart;
	if (sequenceLength == SequenceLength::BARS) {
		int64_t const bar = currentSong->getBarLength();
		length = std::max(bar, (length + bar / 2) / bar * bar);
	}
	ScrubSlot& slot = currentSong->scrubSlots[recordingSlot];
	slot.length = static_cast<int32_t>(std::min<int64_t>(length, INT32_MAX));
	slot.anchor = recordStart;
	slot.playing = true;
	recordingSlot = -1;
}

void ScrubView::endRecording() {
	armedSlot = -1;
	if (recordingSlot >= 0) {
		finishRecording();
	}
}

void ScrubView::pickEncoderClip(int32_t row) {
	Clip* clip = clipForRow(row);
	if (clip == nullptr) {
		return;
	}
	selectedRow = row;
	if (clip == encoderClip) {
		encoderClip = nullptr;
		view.setActiveModControllableTimelineCounter(currentSong);
		return;
	}
	encoderClip = clip;
	view.setActiveModControllableTimelineCounter(clip);
	view.displayOutputName(clip->output, true, clip);
}

// Back in step with the song, as if never scrubbed
void ScrubView::resync(Clip& clip) {
	if (AudioClip* audioClip = asAudio(&clip)) {
		audioClip->setReversedLive(false);
	}
	clip.scrubRandomOn = false;
	clip.clearScrub();
	session.reSyncClipToSongTicks(&clip);
	captureEvent(clip, ScrubEventKind::RESET, 0, 0, nowTick());
}

// The FX live on the song, so its params are what has to be active, even if a clip has the gold encoders.
void ScrubView::fxPad(int32_t x, int32_t y, bool on) {
	if (encoderClip != nullptr) {
		view.setActiveModControllableTimelineCounter(currentSong);
	}
	performanceView.momentaryFxPad(x, y, on);
	if (encoderClip != nullptr) {
		view.setActiveModControllableTimelineCounter(encoderClip);
	}
}

void ScrubView::showMenuLeds(bool on) {
	indicator_leds::setLedState(IndicatorLED::SCALE_MODE, on);
	indicator_leds::setLedState(IndicatorLED::CROSS_SCREEN_EDIT, on);
}

void ScrubView::exitView() {
	endRecording();
	showMenuLeds(false);
	fxGrid = false;
	indicator_leds::setLedState(IndicatorLED::KEYBOARD, false);
	close();
}

// --- Input -----------------------------------------------------------------------------------------------------

ActionResult ScrubView::padAction(int32_t x, int32_t y, int32_t velocity) {
	bool const on = velocity != 0;
	int32_t const row = rowForY(y);

	if (sdRoutineLock) {
		return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
	}

	if (x >= kDisplayWidth) {
		if (on && x == kResyncColumn && y == kResetAllRow) {
			for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
				resync(*currentSong->sessionClips.getClipAtIndex(i));
			}
			uiNeedsRendering(this);
			return ActionResult::DEALT_WITH;
		}
		Clip* clip = row >= 0 ? clipForRow(row) : nullptr;
		if (clip == nullptr || !on) {
			return ActionResult::DEALT_WITH;
		}
		selectedRow = row;
		if (x == kResyncColumn) {
			resync(*clip);
		}
		else {
			session.toggleClipStatus(clip, nullptr, Buttons::isShiftButtonPressed(), kInternalButtonPressLatency);
		}
	}
	else if (fxGrid) {
		fxPad(x, y, on);
	}
	else if (y == kFxRow) {
		fxPad(x, kFxRowStrength[x], on);
	}
	else if (row >= 0) {
		if (on && Buttons::isShiftButtonPressed()) {
			pickEncoderClip(row);
		}
		else {
			trackRowPress(row, x, on);
		}
	}
	else if (y == kControlRow && x < kNumScrubSlots) {
		slotPress(x, on);
	}
	else if (!on) {
		return ActionResult::DEALT_WITH;
	}
	else if (y == kControlRow) {
		if (x == kCutPageColumn) {
			page = Page::CUT;
		}
		else if (x == kSpeedPageColumn) {
			page = Page::SPEED;
		}
	}

	uiNeedsRendering(this);
	refreshDisplay();
	return ActionResult::DEALT_WITH;
}

void ScrubView::trackRowPress(int32_t row, int32_t x, bool on) {
	if (!on) {
		if (heldStep[row] == x) {
			heldStep[row] = -1;
		}
		return;
	}

	Clip* clip = clipForRow(row);
	if (clip == nullptr || !scrubbable(*clip)) {
		return;
	}
	selectedRow = row;

	if (page == Page::CUT) {
		if (!isPlaying(*clip)) {
			return;
		}
		if (heldStep[row] >= 0 && heldStep[row] != x) {
			loop(*clip, heldStep[row], x);
			return;
		}
		uint32_t const now = AudioEngine::audioSampleTimer;
		if (lastTapStep[row] == x && now - lastTapTime[row] < kDoubleTapSamples) {
			lastTapStep[row] = -1;
			loop(*clip, x, x);
		}
		else {
			lastTapStep[row] = static_cast<int8_t>(x);
			lastTapTime[row] = now;
			cut(*clip, x);
		}
		heldStep[row] = static_cast<int8_t>(x);
		return;
	}

	AudioClip* audioClip = asAudio(clip);
	if (audioClip == nullptr) {
		return;
	}
	if (x == kReverseColumn) {
		audioClip->setReversedLive(!audioClip->sampleControls.reversed);
		captureEvent(*clip, ScrubEventKind::REVERSE, 0, 0, nowTick());
	}
	else if (x >= kOctaveColumn + kMinOctave && x <= kOctaveColumn + kMaxOctave) {
		audioClip->setOctaveLive(x - kOctaveColumn);
		captureEvent(*clip, ScrubEventKind::OCTAVE, x - kOctaveColumn, 0, nowTick());
	}
}

ActionResult ScrubView::buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) {
	using namespace deluge::hid::button;

	if (b == BACK) {
		if (on) {
			exitView();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == KEYBOARD) {
		if (on) {
			fxGrid = !fxGrid;
			indicator_leds::setLedState(IndicatorLED::KEYBOARD, fxGrid);
			uiNeedsRendering(this);
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SCALE_MODE || b == CROSS_SCREEN_EDIT) {
		if (on) {
			menuPage = menuPage == 1 ? 2 : 1;
			refreshDisplay();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SELECT_ENC) {
		if (on && menuPage == 2) {
			randomItem = randomItem == RandomItem::MODE ? RandomItem::CHANCE : RandomItem::MODE;
			refreshDisplay();
		}
		else if (on) {
			menuItem = menuItem == MenuItem::QUANTIZE ? MenuItem::SEQUENCE_LENGTH : MenuItem::QUANTIZE;
			refreshDisplay();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SAVE && heldSlot >= 0) {
		if (on) {
			clearSlot(heldSlot);
			heldSlotUsed = true;
			uiNeedsRendering(this);
		}
		return ActionResult::DEALT_WITH;
	}
	// Play, record, tempo, shift etc. keep their global behaviour.
	return ActionResult::NOT_DEALT_WITH;
}

void ScrubView::selectEncoderAction(int8_t offset) {
	if (menuPage == 2) {
		if (Clip* clip = clipForRow(selectedRow)) {
			if (randomItem == RandomItem::MODE) {
				clip->scrubRandomOn = !clip->scrubRandomOn;
			}
			else {
				clip->scrubRandomChance = std::clamp<int32_t>(clip->scrubRandomChance + offset * 5, 5, 100);
			}
		}
		uiNeedsRendering(this);
		refreshDisplay();
		return;
	}
	if (menuItem == MenuItem::SEQUENCE_LENGTH) {
		sequenceLength = sequenceLength == SequenceLength::BARS ? SequenceLength::FREE : SequenceLength::BARS;
		refreshDisplay();
		return;
	}
	int32_t const n = static_cast<int32_t>(Quantize::NUM);
	quantize = static_cast<Quantize>((static_cast<int32_t>(quantize) + offset % n + n) % n);
	refreshDisplay();
}

ActionResult ScrubView::verticalEncoderAction(int32_t offset, bool inCardRoutine) {
	int32_t const newScroll = std::clamp<int32_t>(scroll - offset, 0, std::max<int32_t>(numClips() - kNumRows, 0));
	if (newScroll != scroll) {
		scroll = newScroll;
		std::fill(std::begin(heldStep), std::end(heldStep), -1);
		std::fill(std::begin(lastTapStep), std::end(lastTapStep), -1);
		uiNeedsRendering(this);
		refreshDisplay();
	}
	return ActionResult::DEALT_WITH;
}

// --- Display ---------------------------------------------------------------------------------------------------

namespace {
constexpr const char* kQuantNames[] = {"OFF", "1/16", "1/8", "1/4", "BAR"};
constexpr const char* kQuantShort[] = {"QOFF", "Q16", "Q8", "Q4", "QBAR"};
} // namespace

void ScrubView::refreshDisplay() {
	if (getCurrentUI() != this) {
		return;
	}
	if (display->haveOLED()) {
		renderUIsForOled();
		return;
	}
	if (menuPage == 2) {
		Clip const* clip = clipForRow(selectedRow);
		char text[5] = "----";
		if (clip != nullptr && randomItem == RandomItem::CHANCE) {
			snprintf(text, sizeof(text), "%d", static_cast<int>(clip->scrubRandomChance));
		}
		else if (clip != nullptr) {
			snprintf(text, sizeof(text), "%s", clip->scrubRandomOn ? "RND" : "ROFF");
		}
		display->setText(text);
		return;
	}
	if (menuItem == MenuItem::SEQUENCE_LENGTH) {
		display->setText(sequenceLength == SequenceLength::BARS ? "BARS" : "FREE");
		return;
	}
	display->setText(kQuantShort[static_cast<int32_t>(quantize)]);
}

// Laid out like the horizontal menus
void ScrubView::renderRandomPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Clip* clip = clipForRow(selectedRow);
	char line[32];
	int32_t const titleY = OLED_MAIN_TOPMOST_PIXEL + 1;
	snprintf(line, sizeof(line), "RANDOM %.8s",
	         (clip != nullptr && clip->output != nullptr) ? clip->output->name.get() : "");
	canvas.drawString(line, 0, titleY, kTextSpacingX, kTextSpacingY);
	canvas.drawStringAlignRight("2/2", titleY, kTextSpacingX, kTextSpacingY);
	if (clip == nullptr) {
		return;
	}

	constexpr int32_t baseY = 14 + OLED_MAIN_TOPMOST_PIXEL;
	constexpr int32_t boxHeight = 25;
	constexpr int32_t columnWidth = OLED_MAIN_WIDTH_PIXELS / 4;
	int32_t const labelY = baseY + boxHeight - kTextSpacingY;

	snprintf(line, sizeof(line), "%d%%", static_cast<int>(clip->scrubRandomChance));
	char const* const values[] = {clip->scrubRandomOn ? "ON" : "OFF", line};
	char const* const labels[] = {"MODE", "CHANCE"};
	for (int32_t i = 0; i < 2; i++) {
		int32_t const x = i * columnWidth;
		canvas.drawStringCentered(values[i], x, baseY + 2, kTextSpacingX, kTextSpacingY, columnWidth);
		canvas.drawStringCentered(labels[i], x, labelY, kTextSpacingX, kTextSpacingY, columnWidth);
		if (static_cast<int32_t>(randomItem) == i) {
			canvas.invertAreaRounded(x + 1, columnWidth - 3, labelY, labelY + kTextSpacingY - 1);
		}
	}
}

void ScrubView::renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) {
	if (menuPage == 2) {
		renderRandomPage(canvas);
		return;
	}

	Clip* clip = clipForRow(selectedRow);
	char line[32];
	int32_t y = OLED_MAIN_TOPMOST_PIXEL + 2;

	canvas.drawStringAlignRight("1/2", y, kTextSpacingX, kTextSpacingY);

	snprintf(line, sizeof(line), "SCRUB  %d/%d  %s", static_cast<int>(scroll + selectedRow + 1),
	         static_cast<int>(numClips()), page == Page::CUT ? "CUT" : "SPEED");
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	if (clip != nullptr) {
		char const* name = clip->output != nullptr ? clip->output->name.get() : "";
		char const* marker = clip == encoderClip ? "*" : "";
		if (AudioClip* audioClip = asAudio(clip)) {
			snprintf(line, sizeof(line), "%s%.10s %s oct%+d%s", marker, name, isPlaying(*clip) ? "PLAY" : "STOP",
			         static_cast<int>(octaveOf(*audioClip)), audioClip->sampleControls.reversed ? " REV" : "");
		}
		else {
			snprintf(line, sizeof(line), "%s%.10s %s", marker, name, isPlaying(*clip) ? "PLAY" : "STOP");
		}
	}
	else {
		snprintf(line, sizeof(line), "No clips");
	}
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	bool const onLength = menuItem == MenuItem::SEQUENCE_LENGTH;
	snprintf(line, sizeof(line), "%sQ %s%s %sSeq %s%s", onLength ? "" : "[",
	         kQuantNames[static_cast<int32_t>(quantize)], onLength ? "" : "]", onLength ? "[" : "",
	         sequenceLength == SequenceLength::BARS ? "BARS" : "FREE", onLength ? "]" : "");
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
}

// --- Pads ------------------------------------------------------------------------------------------------------

namespace {
struct Hasher {
	uint32_t hash = 2166136261u;
	void operator()(uint32_t value) { hash = (hash ^ value) * 16777619u; }
};
} // namespace

uint32_t ScrubView::padSignature() const {
	Hasher mix;
	mix(blinkOn());
	mix(static_cast<uint32_t>(page));
	mix(scroll);
	mix(selectedRow);
	mix(masterNow);
	mix(static_cast<uint32_t>(armedSlot));
	mix(static_cast<uint32_t>(recordingSlot));
	for (ScrubSlot const& slot : currentSong->scrubSlots) {
		mix((slot.length > 0) | (slot.playing << 1));
	}
	for (int32_t row = 0; row < kNumRows; row++) {
		Clip* clip = clipForRow(row);
		if (clip == nullptr) {
			continue;
		}
		mix(reinterpret_cast<uintptr_t>(clip));
		bool const playing = isPlaying(*clip);
		mix(playing | (soundReversed(*clip) << 1) | (clip->scrubRandomOn << 2)
		    | (static_cast<uint32_t>(clip->armState) << 3));
		if (AudioClip const* audioClip = asAudio(clip)) {
			mix(audioClip->sampleHolder.transpose);
		}
		mix(clip->scrub.loopStart);
		mix(clip->scrub.loopEnd);
		if (playing && scrubbable(*clip)) {
			mix(currentStep(*clip));
		}
	}
	return mix.hash;
}

// Only what the OLED shows, so moving playheads don't trigger a redraw every step.
uint32_t ScrubView::displaySignature() const {
	Hasher mix;
	mix(static_cast<uint32_t>(page));
	mix(scroll);
	mix(selectedRow);
	mix(static_cast<uint32_t>(quantize));
	mix(static_cast<uint32_t>(menuItem));
	mix(static_cast<uint32_t>(sequenceLength));
	mix(reinterpret_cast<uintptr_t>(encoderClip));
	mix(menuPage);
	mix(static_cast<uint32_t>(randomItem));
	if (Clip* clip = clipForRow(selectedRow)) {
		mix(reinterpret_cast<uintptr_t>(clip));
		mix(isPlaying(*clip) | (soundReversed(*clip) << 1) | (clip->scrubRandomOn << 2));
		mix(clip->scrubRandomChance);
		if (AudioClip const* audioClip = asAudio(clip)) {
			mix(audioClip->sampleHolder.transpose);
		}
	}
	return mix.hash;
}

void ScrubView::graphicsRoutine() {
	masterNow = levelSegment(std::max(AudioEngine::approxRMSLevel.l, AudioEngine::approxRMSLevel.r));
	if (playbackHandler.isEitherClockActive()) {
		recordLastTick = std::max(recordLastTick, nowTick());
	}
	else {
		endRecording();
	}
	uint32_t const pads = padSignature();
	if (pads != lastPadSignature) {
		lastPadSignature = pads;
		uiNeedsRendering(this);
	}
	uint32_t const text = displaySignature();
	if (text != lastDisplaySignature) {
		lastDisplaySignature = text;
		if (display->haveOLED()) {
			renderUIsForOled();
		}
	}
}

bool ScrubView::renderMainPads(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
                               uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth], bool drawUndefinedArea) {
	if (image == nullptr) {
		return true;
	}

	for (int32_t y = 0; y < kDisplayHeight; y++) {
		if (!(whichRows & (1 << y))) {
			continue;
		}
		RGB* row = image[y];
		std::fill(row, row + kDisplayWidth, colours::black);
		int32_t const r = rowForY(y);

		if (fxGrid) {
			performanceView.renderFxRow(row, y);
		}
		else if (y == kControlRow) {
			for (int32_t i = 0; i < kNumScrubSlots; i++) {
				ScrubSlot const& slot = currentSong->scrubSlots[i];
				if (i == recordingSlot) {
					row[i] = colours::red;
				}
				else if (i == armedSlot) {
					row[i] = blinkOn() ? colours::red : colours::black;
				}
				else if (slot.length > 0) {
					row[i] = slot.playing ? colours::green : colours::green.dim(3);
				}
				else {
					row[i] = colours::grey.dim(3);
				}
			}
			row[kCutPageColumn] = page == Page::CUT ? colours::white : colours::grey;
			row[kSpeedPageColumn] = page == Page::SPEED ? colours::white : colours::grey;
		}
		else if (y == kFxRow) {
			for (int32_t x = 0; x < kDisplayWidth; x++) {
				row[x] = performanceView.fxPadColour(x);
			}
		}
		else if (r >= 0) {
			Clip* clip = clipForRow(r);
			if (clip == nullptr || !scrubbable(*clip)) {
				continue;
			}
			RGB const colour = clipColour(clip);
			bool const playing = isPlaying(*clip);

			if (page == Page::CUT) {
				int32_t first = 0;
				int32_t last = kSteps - 1;
				bool const looping = loopSteps(*clip, first, last);
				for (int32_t x = first; x <= last; x++) {
					row[x] = colour.dim(looping ? 3 : 5);
				}
				if (playing) {
					row[currentStep(*clip)] = colour;
				}
			}
			else if (AudioClip* audioClip = asAudio(clip)) {
				int32_t const octave = octaveOf(*audioClip);
				row[kReverseColumn] = audioClip->sampleControls.reversed ? colours::purple : colours::grey;
				for (int32_t o = kMinOctave; o <= kMaxOctave; o++) {
					row[kOctaveColumn + o] = (o == octave) ? colour : (o == 0 ? colour.dim(4) : colours::grey);
				}
			}
		}
	}

	if (occupancyMask != nullptr) {
		for (int32_t y = 0; y < kDisplayHeight; y++) {
			std::fill(occupancyMask[y], occupancyMask[y] + kDisplayWidth, 64);
		}
	}
	return true;
}

bool ScrubView::renderSidebar(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
                              uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth]) {
	if (image == nullptr) {
		return true;
	}

	bool const blink = blinkOn();

	for (int32_t y = 0; y < kDisplayHeight; y++) {
		if (!(whichRows & (1 << y))) {
			continue;
		}
		image[y][kResyncColumn] = y == kResetAllRow ? colours::white : colours::black;
		image[y][kLaunchColumn] = y == kLevelRow ? levelColour(masterNow) : colours::black;
		int32_t const r = rowForY(y);
		Clip* clip = r >= 0 ? clipForRow(r) : nullptr;
		if (clip == nullptr) {
			continue;
		}
		bool const playing = currentSong->isClipActive(clip);
		bool const offGrid = clip->scrub.loopStart >= 0 || clip->scrub.jumpAtTick >= 0 || clip->scrubRandomOn;
		image[y][kResyncColumn] = offGrid ? colours::orange : colours::orange.dim(4);
		if (clip->armState != ArmState::OFF) {
			image[y][kLaunchColumn] = blink ? colours::green : colours::black;
		}
		else {
			image[y][kLaunchColumn] = playing ? colours::green : colours::red_dull;
		}
	}
	return true;
}
