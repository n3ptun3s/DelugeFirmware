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
#include "gui/views/mlre_view.h"
#include "hid/buttons.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "lib/printf.h" // The firmware's snprintf - newlib's pulls in file I/O stubs that don't exist here
#include "model/clip/audio_clip.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/sample/sample.h"
#include "model/song/song.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>

namespace colours = deluge::gui::colours;

ScrubView scrubView{};

namespace {

constexpr int32_t kSteps = kDisplayWidth;
constexpr int32_t kControlRow = kDisplayHeight - 1;
constexpr int32_t kSelectRow = 0;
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

[[nodiscard]] bool isPlaying(AudioClip const& clip) {
	return playbackHandler.isEitherClockActive() && currentSong->isClipActive(&clip);
}

[[nodiscard]] bool hasSample(AudioClip const& clip) {
	return clip.sampleHolder.audioFile != nullptr && !static_cast<Sample*>(clip.sampleHolder.audioFile)->unplayable
	       && clip.loopLength >= kSteps;
}

// Clip position where step k begins, k = 0..16
[[nodiscard]] int32_t stepBoundary(AudioClip const& clip, int32_t k) {
	return static_cast<int32_t>(static_cast<int64_t>(clip.loopLength) * k / kSteps);
}

// Steps count through the audio, so when the sample plays reversed they run right to left through the Clip.
[[nodiscard]] int32_t posForStep(AudioClip const& clip, int32_t step) {
	return clip.sampleControls.reversed ? clip.loopLength - stepBoundary(clip, step + 1) : stepBoundary(clip, step);
}

[[nodiscard]] int32_t stepForPos(AudioClip const& clip, int32_t pos) {
	int32_t const step = std::clamp<int32_t>(static_cast<int64_t>(pos) * kSteps / clip.loopLength, 0, kSteps - 1);
	return clip.sampleControls.reversed ? kSteps - 1 - step : step;
}

[[nodiscard]] int32_t currentStep(AudioClip const& clip) {
	return stepForPos(clip, static_cast<int32_t>(clip.getLivePos() % static_cast<uint32_t>(clip.loopLength)));
}

[[nodiscard]] int32_t octaveOf(AudioClip const& clip) {
	return std::clamp<int32_t>(clip.sampleHolder.transpose / 12, kMinOctave, kMaxOctave);
}

// The loop as a step range, or false if there's none
[[nodiscard]] bool loopSteps(AudioClip const& clip, int32_t& first, int32_t& last) {
	if (clip.scrub.loopStart < 0 || clip.scrub.loopEnd <= clip.scrub.loopStart) {
		return false;
	}
	int32_t const a = stepForPos(clip, clip.scrub.loopStart);
	int32_t const b = stepForPos(clip, clip.scrub.loopEnd - 1);
	first = std::min(a, b);
	last = std::max(a, b);
	return true;
}

} // namespace

bool ScrubView::opened() {
	focusRegained();
	return true;
}

void ScrubView::focusRegained() {
	std::fill(std::begin(heldStep), std::end(heldStep), -1);
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numAudioClips() - kNumRows, 0));
	lastPadSignature = 0;
	lastDisplaySignature = 0;
	uiNeedsRendering(this);
	refreshDisplay();
}

// --- Clips -----------------------------------------------------------------------------------------------------

// Rows follow song view top to bottom, which is from the highest session index down.
AudioClip* ScrubView::clipForRow(int32_t row) const {
	int32_t wanted = scroll + row;
	for (int32_t i = currentSong->sessionClips.getNumElements() - 1; i >= 0; i--) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		if (clip->type == ClipType::AUDIO && wanted-- == 0) {
			return static_cast<AudioClip*>(clip);
		}
	}
	return nullptr;
}

int32_t ScrubView::numAudioClips() const {
	int32_t count = 0;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		count += currentSong->sessionClips.getClipAtIndex(i)->type == ClipType::AUDIO;
	}
	return count;
}

// Swung tick of the next grid line. A press up to an eighth of a grid step late still counts for the line just
// gone, so the result can lie slightly in the past; the Clip then jumps ahead by the difference.
int64_t ScrubView::jumpTick() const {
	int64_t const now =
	    playbackHandler.lastSwungTickActioned + playbackHandler.getNumSwungTicksInSinceLastActionedSwungTick();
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

void ScrubView::cut(AudioClip& clip, int32_t step) {
	clip.scrub.loopStart = -1;
	clip.scrub.loopEnd = -1;
	clip.scrubJump(posForStep(clip, step), jumpTick());
}

void ScrubView::loop(AudioClip& clip, int32_t first, int32_t last) {
	if (first > last) {
		std::swap(first, last);
	}
	int32_t const start = std::min(posForStep(clip, first), posForStep(clip, last));
	int32_t const end = std::max(posForStep(clip, first), posForStep(clip, last)) + clip.loopLength / kSteps;
	clip.setScrubLoop(start, std::min(end, clip.loopLength));
	clip.scrubJump(start, jumpTick());
}

// Same steps as the audio clip reverse menu, plus mirroring the playhead and loop so the sound carries on from where
// it is, just backwards.
void ScrubView::toggleReverse(AudioClip& clip) {
	bool const active = isPlaying(clip) && clip.voiceSample != nullptr;
	int32_t const length = clip.loopLength;

	clip.unassignVoiceSample(false);
	clip.sampleControls.reversed = !clip.sampleControls.reversed;
	if (clip.sampleControls.isCurrentlyReversed()) {
		uint64_t const lengthInSamples = static_cast<Sample*>(clip.sampleHolder.audioFile)->lengthInSamples;
		if (clip.sampleHolder.endPos > lengthInSamples) {
			clip.sampleHolder.endPos = lengthInSamples;
		}
	}
	clip.sampleHolder.claimClusterReasons(clip.sampleControls.isCurrentlyReversed());

	if (clip.scrub.loopStart >= 0) {
		int32_t const start = clip.scrub.loopStart;
		clip.scrub.loopStart = length - clip.scrub.loopEnd;
		clip.scrub.loopEnd = length - start;
	}
	clip.scrub.jumpAtTick = -1;

	if (active) {
		char modelStackMemory[MODEL_STACK_MAX_SIZE];
		ModelStackWithTimelineCounter* modelStack =
		    setupModelStackWithTimelineCounter(modelStackMemory, currentSong, &clip);
		clip.setPos(modelStack, (length - clip.lastProcessedPos) % length, true);
		clip.resumePlayback(modelStack, true);
	}
}

void ScrubView::setOctave(AudioClip& clip, int32_t octave) {
	clip.sampleHolder.transpose = static_cast<int16_t>(octave * 12);
	clip.sampleHolder.recalculateNeutralPhaseIncrement();
}

// --- Input -----------------------------------------------------------------------------------------------------

ActionResult ScrubView::padAction(int32_t x, int32_t y, int32_t velocity) {
	bool const on = velocity != 0;
	int32_t const row = rowForY(y);

	if (sdRoutineLock) {
		return ActionResult::REMIND_ME_OUTSIDE_CARD_ROUTINE;
	}

	if (x >= kDisplayWidth) {
		AudioClip* clip = row >= 0 ? clipForRow(row) : nullptr;
		if (clip == nullptr || !on) {
			return ActionResult::DEALT_WITH;
		}
		selectedRow = row;
		if (x == kResyncColumn) {
			clip->clearScrub();
			session.reSyncClipToSongTicks(clip);
		}
		else {
			session.toggleClipStatus(clip, nullptr, false, kInternalButtonPressLatency);
		}
	}
	else if (row >= 0) {
		trackRowPress(row, x, on);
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
	else if (y == kSelectRow && x < kNumRows && clipForRow(x) != nullptr) {
		selectedRow = x;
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

	AudioClip* clip = clipForRow(row);
	if (clip == nullptr || !hasSample(*clip)) {
		return;
	}
	selectedRow = row;

	if (page == Page::CUT) {
		if (!isPlaying(*clip)) {
			return;
		}
		if (heldStep[row] >= 0 && heldStep[row] != x) {
			loop(*clip, heldStep[row], x);
		}
		else {
			heldStep[row] = static_cast<int8_t>(x);
			cut(*clip, x);
		}
		return;
	}

	if (x == kReverseColumn) {
		toggleReverse(*clip);
	}
	else if (x >= kOctaveColumn + kMinOctave && x <= kOctaveColumn + kMaxOctave) {
		setOctave(*clip, x - kOctaveColumn);
	}
}

ActionResult ScrubView::buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) {
	using namespace deluge::hid::button;

	if (b == KEYBOARD && Buttons::isShiftButtonPressed()) {
		if (on) {
			changeUISideways(&mlreView);
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == BACK || b == KEYBOARD) {
		if (on) {
			close();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SELECT_ENC) {
		return ActionResult::DEALT_WITH;
	}
	// Play, record, tempo, shift etc. keep their global behaviour.
	return ActionResult::NOT_DEALT_WITH;
}

void ScrubView::selectEncoderAction(int8_t offset) {
	int32_t const n = static_cast<int32_t>(Quantize::NUM);
	quantize = static_cast<Quantize>((static_cast<int32_t>(quantize) + offset % n + n) % n);
	refreshDisplay();
}

ActionResult ScrubView::verticalEncoderAction(int32_t offset, bool inCardRoutine) {
	int32_t const newScroll = std::clamp<int32_t>(scroll - offset, 0, std::max<int32_t>(numAudioClips() - kNumRows, 0));
	if (newScroll != scroll) {
		scroll = newScroll;
		std::fill(std::begin(heldStep), std::end(heldStep), -1);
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
	display->setText(kQuantShort[static_cast<int32_t>(quantize)]);
}

void ScrubView::renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) {
	AudioClip* clip = clipForRow(selectedRow);
	char line[32];
	int32_t y = OLED_MAIN_TOPMOST_PIXEL + 2;

	snprintf(line, sizeof(line), "SCRUB  %d/%d  %s", static_cast<int>(scroll + selectedRow + 1),
	         static_cast<int>(numAudioClips()), page == Page::CUT ? "CUT" : "SPEED");
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	if (clip != nullptr) {
		char const* name = clip->output != nullptr ? clip->output->name.get() : "";
		snprintf(line, sizeof(line), "%.10s %s oct%+d%s", name, isPlaying(*clip) ? "PLAY" : "STOP",
		         static_cast<int>(octaveOf(*clip)), clip->sampleControls.reversed ? " REV" : "");
	}
	else {
		snprintf(line, sizeof(line), "No audio clips");
	}
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	snprintf(line, sizeof(line), "Quantize %s", kQuantNames[static_cast<int32_t>(quantize)]);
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
	for (int32_t row = 0; row < kNumRows; row++) {
		AudioClip const* clip = clipForRow(row);
		if (clip == nullptr) {
			continue;
		}
		mix(reinterpret_cast<uintptr_t>(clip));
		bool const playing = isPlaying(*clip);
		mix(playing | (clip->sampleControls.reversed << 1) | (static_cast<uint32_t>(clip->armState) << 2));
		mix(clip->sampleHolder.transpose);
		mix(clip->scrub.loopStart);
		mix(clip->scrub.loopEnd);
		if (playing && hasSample(*clip)) {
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
	if (AudioClip const* clip = clipForRow(selectedRow)) {
		mix(isPlaying(*clip) | (clip->sampleControls.reversed << 1));
		mix(clip->sampleHolder.transpose);
	}
	return mix.hash;
}

void ScrubView::graphicsRoutine() {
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

		if (y == kControlRow) {
			row[kCutPageColumn] = page == Page::CUT ? colours::white : colours::grey;
			row[kSpeedPageColumn] = page == Page::SPEED ? colours::white : colours::grey;
		}
		else if (y == kSelectRow) {
			for (int32_t i = 0; i < kNumRows; i++) {
				if (AudioClip* clip = clipForRow(i)) {
					row[i] = (i == selectedRow) ? clip->getColour() : clip->getColour().dim(4);
				}
			}
		}
		else if (r >= 0) {
			AudioClip* clip = clipForRow(r);
			if (clip == nullptr || !hasSample(*clip)) {
				continue;
			}
			RGB const colour = clip->getColour();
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
			else {
				int32_t const octave = octaveOf(*clip);
				row[kReverseColumn] = clip->sampleControls.reversed ? colours::purple : colours::grey;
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
		image[y][kResyncColumn] = colours::black;
		image[y][kLaunchColumn] = colours::black;
		int32_t const r = rowForY(y);
		AudioClip* clip = r >= 0 ? clipForRow(r) : nullptr;
		if (clip == nullptr) {
			continue;
		}
		bool const playing = currentSong->isClipActive(clip);
		bool const offGrid = clip->scrub.loopStart >= 0 || clip->scrub.jumpAtTick >= 0;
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
