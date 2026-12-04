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
#include "dsp/delay/delay.h"
#include "gui/colour/palette.h"
#include "gui/views/performance_view.h"
#include "gui/views/session_view.h"
#include "gui/views/view.h"
#include "hid/buttons.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "hid/led/indicator_leds.h"
#include "hid/led/pad_leds.h"
#include "io/midi/learned_midi.h"
#include "io/midi/midi_engine.h"
#include "lib/printf.h" // The firmware's snprintf - newlib's pulls in file I/O stubs that don't exist here
#include "model/clip/audio_clip.h"
#include "model/instrument/instrument.h"
#include "model/mod_controllable/mod_controllable_audio.h"
#include "model/model_stack.h"
#include "model/output.h"
#include "model/sample/sample.h"
#include "model/settings/runtime_feature_settings.h"
#include "model/song/song.h"
#include "model/sync.h"
#include "modulation/automation/auto_param.h"
#include "modulation/params/param.h"
#include "modulation/params/param_collection.h"
#include "modulation/params/param_set.h"
#include "playback/mode/session.h"
#include "playback/playback_handler.h"
#include "processing/audio_output.h"
#include "processing/engines/audio_engine.h"
#include "storage/flash_storage.h"
#include "util/d_stringbuf.h"
#include "util/exceptions.h"
#include "util/functions.h"
#include "util/waves.h"
#include <algorithm>
#include <array>
#include <bit>
#include <climits>

namespace colours = deluge::gui::colours;
namespace params = deluge::modulation::params;

ScrubView scrubView{};

namespace {

constexpr int32_t kSteps = kDisplayWidth;
constexpr int32_t kControlRow = kDisplayHeight - 1;
constexpr int32_t kFxRow = 0;
constexpr int32_t kResetAllRow = 0;
constexpr int32_t kLevelRow = kDisplayHeight - 1;
constexpr int32_t kNumFxMacros = 8;
constexpr int32_t kRepeatColumn = 8;
constexpr int32_t kNumRepeats = 4;
constexpr int32_t kAutoColumn = 12;
constexpr int32_t kRandomAllColumn = 13;
constexpr int32_t kStutterColumn = 14;
constexpr int32_t kStutterGridRows[] = {3, 5}; // Rows of the performance FX grid, so rates of its stutter column
constexpr int32_t kAutoCycles[kNumRepeats] = {2, 2, 2, 4}; // How many times each repeat rate plays in an auto build
constexpr uint32_t kDoubleTapSamples = kSampleRate * 3 / 10;
constexpr int32_t kResampleColumn = 8;
constexpr int32_t kShuffleColumn = 13; // Over random all, which it is a tidier relative of
constexpr int32_t kLoopColumn = 9;     // New audio clip, armed to record a loop from the input
constexpr int32_t kNewClipColumn = 10; // The empty row does this too, but only while one is in view
// Bars the LENGTH page turns through, for the resample and for stretching a recorded automation
constexpr int32_t kBarLadder[] = {1, 2, 4, 8, 16, 32, 64};
constexpr int32_t kNumBarLadderSteps = sizeof(kBarLadder) / sizeof(kBarLadder[0]);
// Length a new recording of an automation gets. The first two end where the playing does; the rest end themselves.
constexpr int32_t kSeqLengthBars[] = {0, 0, 1, 2, 4, 8, 16, 32};
constexpr int32_t kNumSeqLengths = sizeof(kSeqLengthBars) / sizeof(kSeqLengthBars[0]);
constexpr int32_t kFirstFixedSeqLength = 2;
constexpr int32_t kCutPageColumn = 14;
constexpr int32_t kSpeedPageColumn = 15;
constexpr uint8_t kLaneDim = 3; // How far a clip's row dims below its colour on CUT, as a shift
constexpr uint8_t kLoopDim = 2;
// How much of the clip's own colour a marked pad keeps, out of 65536. The rest is white.
constexpr uint16_t kMarkerWhite = 55000;
constexpr int32_t kReverseColumn = 0;
constexpr int32_t kFirstIntervalColumn = 2;
constexpr int32_t kIntervals[] = {-24, -12, -7, -5, -3, 0, 3, 5, 7, 12, 24}; // Semitones
constexpr int32_t kNumIntervals = sizeof(kIntervals) / sizeof(kIntervals[0]);
constexpr int32_t kResyncColumn = kDisplayWidth;
constexpr int32_t kLaunchColumn = kDisplayWidth + 1;
constexpr int32_t kNumGateRates = 3;                            // Ticks per step are a sixteenth, scaled by:
constexpr int32_t kGateRateMultiply[kNumGateRates] = {2, 1, 1}; // ... 1/8, 1/16, 1/32
constexpr int32_t kGateRateDivide[kNumGateRates] = {1, 1, 2};
constexpr uint16_t kGatePatterns[] = {0b1010101010101010, 0b1011011010110110, 0b0011001100110011, 0b1001001001001001};
constexpr int32_t kNumGatePatterns = sizeof(kGatePatterns) / sizeof(kGatePatterns[0]);
constexpr int32_t kNumMenuPages = 12;
constexpr char const* kSyncTypeNames[] = {"EVEN", "TRIP", "DOT"};
constexpr SyncType kSyncTypes[] = {SYNC_TYPE_EVEN, SYNC_TYPE_TRIPLET, SYNC_TYPE_DOTTED};
constexpr int32_t kNumSyncTypes = sizeof(kSyncTypes) / sizeof(kSyncTypes[0]);

int32_t syncTypeIndex(SyncType type) {
	for (int32_t i = 0; i < kNumSyncTypes; i++) {
		if (kSyncTypes[i] == type) {
			return i;
		}
	}
	return 0;
}

constexpr int32_t kMaxFillBars = 64;
constexpr int32_t kMaxFxValue = 50;
constexpr int32_t kLfoDepthOnStart = 20; // So that picking a shape is heard
enum LfoShape : int8_t { LFO_OFF, LFO_SINE, LFO_TRIANGLE, LFO_SAW, LFO_SQUARE, LFO_SAMPLE_HOLD, LFO_NUM_SHAPES };
constexpr int32_t kLfoRate32nds[] = {128, 64, 32, 16, 8, 4, 2, 1}; // 4 bars .. 1/32
constexpr int32_t kNumLfoRates = sizeof(kLfoRate32nds) / sizeof(kLfoRate32nds[0]);
constexpr int32_t kDefaultLfoRate = 4; // 1/4

struct FxParam {
	int16_t global; // On the song, audio clips and kits. Below zero = unused
	int16_t sound;  // On synths
	bool soundPatched;
	int8_t knob;
};
constexpr int32_t kNumFxParams = kNumScrubFxParams;
struct FxMacro {
	ModFXType modFx;
	FxParam params[kNumFxParams];
};
constexpr FxParam kNoFxParam{-1, -1, false, 0};

// Each must be heard by itself, so a filter closes and resonates, and mod FX bring their type along. No param is in two
// macros, other than the two mod FX, which replace each other - that way any of them can end in any order. Knob
// positions read as (knob + 64) / 128 * 50 on the display. Songs, audio clips and kits skip their mod FX altogether
// while feedback sits at its minimum, as it does by default, so that has to come up along with the depth.
constexpr FxMacro kFxMacros[kNumFxMacros] = {
    {ModFXType::NONE,
     {{params::UNPATCHED_LPF_FREQ, params::LOCAL_LPF_FREQ, true, 10},
      {params::UNPATCHED_LPF_RES, params::LOCAL_LPF_RESONANCE, true, -38},
      kNoFxParam,
      kNoFxParam}},
    {ModFXType::NONE,
     {{params::UNPATCHED_HPF_FREQ, params::LOCAL_HPF_FREQ, true, 10},
      {params::UNPATCHED_HPF_RES, params::LOCAL_HPF_RESONANCE, true, -38},
      kNoFxParam,
      kNoFxParam}},
    {ModFXType::NONE,
     {{params::UNPATCHED_DELAY_AMOUNT, params::GLOBAL_DELAY_FEEDBACK, true, -14},
      {params::UNPATCHED_DELAY_RATE, params::GLOBAL_DELAY_RATE, true, 0},
      kNoFxParam,
      kNoFxParam}},
    {ModFXType::NONE,
     {{params::UNPATCHED_REVERB_SEND_AMOUNT, params::GLOBAL_REVERB_AMOUNT, true, 30},
      kNoFxParam,
      kNoFxParam,
      kNoFxParam}},
    // Grain is a mod FX type rather than a param of its own, so it replaces the other two when it comes on. Its four
    // controls are the mod FX params under other names: depth is the mix, feedback the pitch randomness, offset the
    // density (see GlobalEffectable::getParamName).
    {ModFXType::GRAIN,
     {{params::UNPATCHED_MOD_FX_DEPTH, params::GLOBAL_MOD_FX_DEPTH, true, -20},
      {params::UNPATCHED_MOD_FX_RATE, params::GLOBAL_MOD_FX_RATE, true, -10},
      {params::UNPATCHED_MOD_FX_FEEDBACK, params::UNPATCHED_MOD_FX_FEEDBACK, false, -36},
      {params::UNPATCHED_MOD_FX_OFFSET, params::UNPATCHED_MOD_FX_OFFSET, false, 0}}},
    {ModFXType::NONE,
     {{params::UNPATCHED_SAMPLE_RATE_REDUCTION, params::UNPATCHED_SAMPLE_RATE_REDUCTION, false, -15},
      kNoFxParam,
      kNoFxParam,
      kNoFxParam}},
    {ModFXType::FLANGER,
     {{params::UNPATCHED_MOD_FX_DEPTH, params::GLOBAL_MOD_FX_DEPTH, true, -36},
      {params::UNPATCHED_MOD_FX_RATE, params::GLOBAL_MOD_FX_RATE, true, -10},
      {params::UNPATCHED_MOD_FX_FEEDBACK, params::UNPATCHED_MOD_FX_FEEDBACK, false, -36},
      kNoFxParam}},
    {ModFXType::PHASER,
     {{params::UNPATCHED_MOD_FX_DEPTH, params::GLOBAL_MOD_FX_DEPTH, true, -36},
      {params::UNPATCHED_MOD_FX_RATE, params::GLOBAL_MOD_FX_RATE, true, 4},
      {params::UNPATCHED_MOD_FX_FEEDBACK, params::UNPATCHED_MOD_FX_FEEDBACK, false, -36},
      kNoFxParam}},
};
constexpr RGB kFxColours[kNumFxMacros] = {colours::red,          colours::orange, colours::darkblue,  colours::green,
                                          colours::magenta_full, colours::purple, colours::cyan_full, colours::lime};

// An eighth note as a sync level, which depends on the song's tick magnitude the same way the names do
[[nodiscard]] SyncLevel dubDelaySyncLevel() {
	return static_cast<SyncLevel>(
	    std::clamp<int32_t>(7 - currentSong->getInputTickMagnitude(), SYNC_LEVEL_WHOLE, MAX_SYNC_LEVEL));
}

// The value a macro goes to, as the user left it
[[nodiscard]] int32_t fxKnob(int32_t macro, int32_t index) {
	return std::clamp<int32_t>(kFxMacros[macro].params[index].knob + currentSong->scrubFx[macro].knobs[index], -64, 64);
}

[[nodiscard]] constexpr int32_t knobToFxValue(int32_t knob) {
	return ((knob + 64) * kMaxFxValue + 64) / 128;
}

[[nodiscard]] constexpr int32_t fxValueToKnob(int32_t value) {
	return (value * 128 + kMaxFxValue / 2) / kMaxFxValue - 64;
}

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

// The one set by hand, as a random pitch would only flicker over the pads
[[nodiscard]] int32_t clipTranspose(Clip const& clip) {
	return clip.scrubPitch();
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

// clip = nullptr means the song
[[nodiscard]] ModelStackWithAutoParam* fxParamStack(Clip* clip, int32_t param, bool patched, void* memory) {
	if (clip == nullptr) {
		return currentSong->getModelStackWithParam(currentSong->setupModelStackWithSongAsTimelineCounter(memory),
		                                           param);
	}
	ModelStackWithThreeMainThings* modelStack =
	    setupModelStackWithTimelineCounter(memory, currentSong, clip)
	        ->addOtherTwoThingsButNoNoteRow(clip->output->toModControllable(), &clip->paramManager);
	return patched ? modelStack->getPatchedAutoParamFromId(param) : modelStack->getUnpatchedAutoParamFromId(param);
}

[[nodiscard]] ModControllableAudio* fxModControllable(Clip* clip) {
	return clip == nullptr ? &currentSong->globalEffectable
	                       : static_cast<ModControllableAudio*>(clip->output->toModControllable());
}

} // namespace

bool ScrubView::opened() {
	encoderClip = nullptr;
	fxGrid = false;
	fxOn = 0;
	fxLatched = 0;
	numFxUndo = 0;
	chainOn = 0;
	chainRamped = 0;
	gateOn = false;
	gateLatched = false;
	view.setActiveModControllableTimelineCounter(currentSong);
	performanceView.loadDefaultsIfNeeded();
	focusRegained();
	return true;
}

void ScrubView::focusRegained() {
	std::fill(std::begin(heldStep), std::end(heldStep), -1);
	heldRow = -1;
	std::fill(std::begin(lastTapStep), std::end(lastTapStep), -1);
	heldSlot = -1;
	endRecording();
	showMenuLeds(true);
	updateTickSquares();
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numClips() - kNumRows, 0));
	lastPadSignature = 0;
	lastDisplaySignature = 0;
	uiNeedsRendering(this);
	refreshDisplay();
}

// --- Clips -----------------------------------------------------------------------------------------------------

// Rows follow song view top to bottom, which is from the highest session index down.
// The row just under the lowest clip. Only that one takes a press, so a clip can't land in the middle of the list.
bool ScrubView::isNewClipRow(int32_t row) const {
	return clipForRow(row) == nullptr && (row == 0 || clipForRow(row - 1) != nullptr);
}

void ScrubView::newClipRow() {
	OutputType type = FlashStorage::defaultUseLastClipType && sessionView.lastTypeCreated != OutputType::NONE
	                      ? sessionView.lastTypeCreated
	                      : FlashStorage::defaultNewClipType;
	// Audio and CV clips can't be turned into anything else afterwards, which is why song view starts with a synth too
	if (type == OutputType::NONE || type == OutputType::CV || type == OutputType::AUDIO) {
		type = OutputType::SYNTH;
	}
	if (sessionView.createScrubClip(type) == nullptr) {
		return; // It says what went wrong itself
	}
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numClips() - kNumRows, 0));
}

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

	// Past the end of a fixed length, the recording is over: another event would fold back into the loop
	if (recordingSlot >= 0) {
		if (int64_t const fixed = fixedSeqTicks(); fixed > 0 && atTick - recordStart >= fixed) {
			finishRecording();
		}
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
	slotEdit = static_cast<uint8_t>(slotIndex); // What the LENGTH page is about, as fxEdit is for the macros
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
	currentSong->scrubSlots[slotIndex] = ScrubSlot{};
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		bool const hadEvents =
		    std::erase_if(clip->scrubEvents, [slotIndex](ScrubEvent const& event) { return event.slot == slotIndex; })
		    != 0;
		// With nothing left to steer it, the clip would otherwise stay wherever the sequence last put it
		bool const stillSteered = std::ranges::any_of(
		    clip->scrubEvents, [](ScrubEvent const& event) { return currentSong->scrubSlots[event.slot].playing; });
		if (hadEvents && !stillSteered) {
			resyncClip(*clip);
		}
	}
	if (recordingSlot == slotIndex) {
		recordingSlot = -1;
	}
	if (armedSlot == slotIndex) {
		armedSlot = -1;
	}
}

// Ticks a new recording is given, or zero when it ends where the playing ends it
int64_t ScrubView::fixedSeqTicks() const {
	uint8_t const index = currentSong->scrubSeqLength;
	if (index < kFirstFixedSeqLength || index >= kNumSeqLengths) {
		return 0;
	}
	return static_cast<int64_t>(kSeqLengthBars[index]) * currentSong->getBarLength();
}

// The sequence loops from its first cut, so it carries straight on from what was just played.
void ScrubView::finishRecording() {
	int64_t const end =
	    playbackHandler.isEitherClockActive() ? std::max(jumpTick(), recordLastTick + 1) : recordLastTick + 1;
	int64_t length = end - recordStart;
	if (int64_t const fixed = fixedSeqTicks(); fixed > 0) {
		length = fixed; // Set from what was asked for, not from when the overrun was noticed
	}
	else if (currentSong->scrubSeqLength == 0) {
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
	clip->scrubInDrop = !clip->scrubInDrop;
	if (clip->scrubInDrop) {
		selectClip(row);
	}
	char const* text[2] = {clip->scrubInDrop ? "D-IN" : "DOUT", clip->scrubInDrop ? "IN DROP" : "OUT DROP"};
	display->displayPopup(text);
}

// The gold encoders go to the song. The menu pages stay with the track, as what they set belongs to it.
void ScrubView::pickMaster() {
	encoderClip = nullptr;
	view.setActiveModControllableTimelineCounter(currentSong);
	display->displayPopup("MASTER");
}

void ScrubView::emptyDropLane() {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		currentSong->sessionClips.getClipAtIndex(i)->scrubInDrop = false;
	}
	char const* text[2] = {"DALL", "DROP ALL"};
	display->displayPopup(text);
}

// For the menu pages and the gold encoders
void ScrubView::selectClip(int32_t row) {
	Clip* clip = clipForRow(row);
	if (clip == nullptr) {
		return;
	}
	selectedRow = row;
	if (clip != encoderClip) {
		encoderClip = clip;
		view.setActiveModControllableTimelineCounter(clip);
	}
	// A popup, as the OLED gets redrawn right after and would wipe the name drawn by view.displayOutputName
	Output* output = clip->output;
	char const* name = output->name.get();
	if (output->name.isEmpty()) {
		int32_t const channel =
		    output->type == OutputType::AUDIO ? static_cast<int32_t>(static_cast<AudioOutput*>(output)->mode) : 0;
		name = getOutputTypeName(output->type, channel);
	}
	display->displayPopup(name);
}

// Back in step with the song, as if never scrubbed
void ScrubView::resyncClip(Clip& clip) {
	restoreLevel(clip);
	if (AudioClip* audioClip = asAudio(&clip)) {
		audioClip->setReversedLive(false);
	}
	clip.scrubRandomOn = false;
	clip.clearScrub();
	if (playbackHandler.isEitherClockActive()) {
		session.reSyncClipToSongTicks(&clip);
	}
}

void ScrubView::resync(Clip& clip) {
	resyncClip(clip);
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

// --- FX macros -------------------------------------------------------------------------------------------------

bool ScrubView::fxCovers(Clip const& clip) const {
	if (clip.output == nullptr) {
		return false;
	}
	switch (fxTarget) {
	case FxTarget::AUDIO:
		return clip.output->type == OutputType::AUDIO;
	case FxTarget::SYNTH:
		return clip.output->type == OutputType::SYNTH;
	case FxTarget::KIT:
		return clip.output->type == OutputType::KIT;
	default:
		return false;
	}
}

void ScrubView::fxMacroOn(int32_t macro, Clip* clip) {
	FxMacro const& fx = kFxMacros[macro];
	bool const isSynth = clip != nullptr && clip->output->type == OutputType::SYNTH;

	if (fx.modFx != ModFXType::NONE && numFxUndo < kMaxFxUndo) {
		ModControllableAudio* modControllable = fxModControllable(clip);
		fxUndo[numFxUndo++] = FxUndo{
		    clip, kUndoModFx, static_cast<uint8_t>(macro), false, static_cast<int32_t>(modControllable->modFXType_), 0};
		if (!modControllable->setModFXType(fx.modFx)) {
			display->displayPopup("NO RAM"); // Grain wants a buffer of its own and may not get one
		}
	}

	// The dub delay macro brings its sync along, as the mod FX macros bring their type: dotted eighths, which is what
	// the delay's quantise lines up with at the rate the macro sets. Found by the param rather than by index.
	if (fx.params[0].global == params::UNPATCHED_DELAY_AMOUNT && numFxUndo < kMaxFxUndo) {
		Delay& delay = fxModControllable(clip)->delay;
		fxUndo[numFxUndo++] = FxUndo{clip,
		                             kUndoDelaySync,
		                             static_cast<uint8_t>(macro),
		                             false,
		                             delay.syncType | (static_cast<int32_t>(delay.syncLevel) << 8),
		                             0};
		delay.syncType = SYNC_TYPE_DOTTED;
		delay.syncLevel = dubDelaySyncLevel();
	}

	for (int32_t index = 0; index < kNumFxParams; index++) {
		FxParam const& param = fx.params[index];
		if (param.global < 0 || numFxUndo >= kMaxFxUndo) {
			continue;
		}
		int32_t const id = isSynth ? param.sound : param.global;
		bool const patched = isSynth && param.soundPatched;
		char modelStackMemory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* modelStack = fxParamStack(clip, id, patched, modelStackMemory);
		if (modelStack == nullptr || modelStack->autoParam == nullptr) {
			continue;
		}
		int32_t const target = modelStack->paramCollection->knobPosToParamValue(fxKnob(macro, index), modelStack);
		fxUndo[numFxUndo++] = FxUndo{clip,
		                             static_cast<int16_t>(id),
		                             static_cast<uint8_t>(macro),
		                             patched,
		                             modelStack->autoParam->getCurrentValue(),
		                             target};
		modelStack->autoParam->setCurrentValueInResponseToUserInput(target, modelStack, false);
	}
}

void ScrubView::fxMacroOn(int32_t macro) {
	if (kFxMacros[macro].modFx != ModFXType::NONE) {
		for (int32_t other = 0; other < kNumFxMacros; other++) {
			if (other != macro && kFxMacros[other].modFx != ModFXType::NONE) {
				fxMacroOff(other);
			}
		}
	}
	if (fxTarget == FxTarget::MASTER) {
		fxMacroOn(macro, nullptr);
	}
	else {
		for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
			if (fxCovers(*clip)) {
				fxMacroOn(macro, clip);
			}
		}
	}
	fxOn |= 1 << macro;
}

// Backwards, so that with two clips on one output, it's the first's saved mod FX type which is left in place
void ScrubView::fxMacroOff(int32_t macro) {
	for (int32_t i = numFxUndo - 1; i >= 0; i--) {
		FxUndo const undo = fxUndo[i];
		if (undo.macro != macro) {
			continue;
		}
		if (undo.param == kUndoModFx) {
			fxModControllable(undo.clip)->setModFXType(static_cast<ModFXType>(undo.value));
		}
		else if (undo.param == kUndoDelaySync) {
			Delay& delay = fxModControllable(undo.clip)->delay;
			delay.syncType = static_cast<SyncType>(undo.value & 255);
			delay.syncLevel = static_cast<SyncLevel>((undo.value >> 8) & 255);
		}
		else {
			char modelStackMemory[MODEL_STACK_MAX_SIZE];
			ModelStackWithAutoParam* modelStack = fxParamStack(undo.clip, undo.param, undo.patched, modelStackMemory);
			if (modelStack != nullptr && modelStack->autoParam != nullptr) {
				modelStack->autoParam->setCurrentValueInResponseToUserInput(undo.value, modelStack, false);
			}
		}
		std::copy(fxUndo + i + 1, fxUndo + numFxUndo, fxUndo + i);
		numFxUndo--;
	}
	fxOn &= ~(1 << macro);
	fxLatched &= ~(1 << macro);
	chainOn &= ~(1 << macro);
	chainRamped &= ~(1 << macro);
}

void ScrubView::pickFx(int32_t macro) {
	fxEdit = static_cast<uint8_t>(macro);
	if (kFxMacros[macro].params[fxItem].global < 0) {
		fxItem = 0;
		showColumnLeds(true);
	}
}

// A value changed while its macro sounds: the macro goes there too, unless it's still fading in, which gets there
// anyway
void ScrubView::fxRetarget(int32_t macro, int32_t index) {
	FxParam const& param = kFxMacros[macro].params[index];
	for (int32_t i = 0; i < numFxUndo; i++) {
		FxUndo& undo = fxUndo[i];
		bool const isSynth = undo.clip != nullptr && undo.clip->output->type == OutputType::SYNTH;
		if (undo.macro != macro || undo.param != (isSynth ? param.sound : param.global)) {
			continue;
		}
		char modelStackMemory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* modelStack = fxParamStack(undo.clip, undo.param, undo.patched, modelStackMemory);
		if (modelStack == nullptr || modelStack->autoParam == nullptr) {
			continue;
		}
		undo.target = modelStack->paramCollection->knobPosToParamValue(fxKnob(macro, index), modelStack);
		if (!(chainRamped & (1 << macro))) {
			modelStack->autoParam->setCurrentValueInResponseToUserInput(undo.target, modelStack, false);
		}
	}
}

void ScrubView::changeFxValue(int32_t offset) {
	FxParam const& param = kFxMacros[fxEdit].params[fxItem];
	if (param.global < 0) {
		return;
	}
	int32_t const value = std::clamp<int32_t>(knobToFxValue(fxKnob(fxEdit, fxItem)) + offset, 0, kMaxFxValue);
	currentSong->scrubFx[fxEdit].knobs[fxItem] = static_cast<int8_t>(fxValueToKnob(value) - param.knob);
	fxRetarget(fxEdit, fxItem);
}

void ScrubView::changeLfo(int32_t offset) {
	ScrubFx& fx = currentSong->scrubFx[fxEdit];
	if (lfoItem == 0) {
		fx.lfoShape = static_cast<int8_t>((fx.lfoShape + offset % LFO_NUM_SHAPES + LFO_NUM_SHAPES) % LFO_NUM_SHAPES);
		if (fx.lfoShape == LFO_OFF) {
			fxRetarget(fxEdit, 0);
		}
		else if (fx.lfoDepth == 0) {
			fx.lfoDepth = kLfoDepthOnStart;
		}
	}
	else if (lfoItem == 1) {
		fx.lfoRate = static_cast<int8_t>(std::clamp<int32_t>(kDefaultLfoRate + fx.lfoRate + offset, 0, kNumLfoRates - 1)
		                                 - kDefaultLfoRate);
	}
	else {
		fx.lfoDepth = static_cast<int8_t>(std::clamp<int32_t>(fx.lfoDepth + offset, 0, kMaxFxValue));
	}
}

// Menu pages 2 and 8, of the clip last pressed
void ScrubView::changeRandom(int32_t offset) {
	Clip* clip = clipForRow(selectedRow);
	if (clip == nullptr) {
		return;
	}
	auto chance = [offset](uint8_t& value) { value = std::clamp<int32_t>(value + offset * 5, 0, 100); };
	auto option = [offset](uint8_t& value, int32_t num) { value = std::clamp<int32_t>(value + offset, 0, num - 1); };
	if (menuPage == 2) {
		switch (randomItem) {
		case RandomItem::MODE:
			toggleClipRandom(*clip);
			break;
		case RandomItem::CHANCE:
			chance(clip->scrubRandomChance);
			break;
		case RandomItem::RETRIG:
			chance(clip->scrubRetrigChance);
			break;
		case RandomItem::PITCH:
			chance(clip->scrubPitchChance);
			break;
		}
	}
	else if (menuPage == 8) {
		if (rndItem == 0) {
			option(clip->scrubRandomStep, Clip::kNumRandomSteps);
		}
		else if (rndItem == 1) {
			option(clip->scrubRetrigRate, Clip::kNumRetrigRates);
		}
		else if (rndItem == 2) {
			option(clip->scrubPitchRange, Clip::kNumPitchRanges);
		}
		else {
			chance(clip->scrubRevChance);
		}
	}
	else if (diceItem == 0) {
		option(clip->scrubRetrigRamp, Clip::kNumRetrigRamps);
	}
	else if (diceItem == 1) {
		clip->scrubPitchInKey = !clip->scrubPitchInKey;
	}
	else {
		option(clip->scrubLockBars, Clip::kNumLockLengths);
	}
}

// Random for one clip. The menu's MODE column and shift + its resync pad both land here.
// Sync for the song's dub delay, which is what the DUB DELAY macro reaches. The DSP has had triplets and dotted
// all along (Delay::setupWorkingState), there was just no way to pick them from in here.
void ScrubView::changeDelaySync(int32_t offset) {
	Delay& delay = fxModControllable(nullptr)->delay;
	if (dlyItem == 0) {
		int32_t const index = (syncTypeIndex(delay.syncType) + offset % kNumSyncTypes + kNumSyncTypes) % kNumSyncTypes;
		delay.syncType = kSyncTypes[index];
	}
	else {
		// Levels run 1 to 9; SYNC_LEVEL_NONE isn't one you can pick here
		constexpr int32_t num = SYNC_LEVEL_256TH;
		int32_t const level = (static_cast<int32_t>(delay.syncLevel) - 1 + offset % num + num) % num;
		delay.syncLevel = static_cast<SyncLevel>(level + 1);
	}
}

// The level a repeat pad sits at. A stored zero means the rate it always had, which is a quarter note halved once
// per pad - as a sync level that depends on the song's tick magnitude, the same way the names do.
SyncLevel ScrubView::repeatSyncLevel(int32_t index) const {
	uint8_t const value = currentSong->scrubRepeatSync[index];
	if (value != 0) {
		return syncValueToSyncLevel(value);
	}
	return static_cast<SyncLevel>(
	    std::clamp<int32_t>(6 - currentSong->getInputTickMagnitude() + index, SYNC_LEVEL_WHOLE, MAX_SYNC_LEVEL));
}

SyncType ScrubView::repeatSyncType(int32_t index) const {
	uint8_t const value = currentSong->scrubRepeatSync[index];
	return value != 0 ? syncValueToSyncType(value) : SYNC_TYPE_EVEN;
}

// The label leaves the type out, so triplets and dotted say so themselves
void ScrubView::repeatRateName(int32_t index, StringBuf& buffer) const {
	syncValueToStringForHorzMenuLabel(repeatSyncType(index), repeatSyncLevel(index), buffer,
	                                  currentSong->getInputTickMagnitude());
	switch (repeatSyncType(index)) {
	case SYNC_TYPE_TRIPLET:
		buffer.append("T");
		break;
	case SYNC_TYPE_DOTTED:
		buffer.append("D");
		break;
	default:
		break;
	}
}

// Even levels first, then triplets, then dotted, as the firmware's own sync menus go
void ScrubView::changeRepeatSync(int32_t offset) {
	uint8_t& value = currentSong->scrubRepeatSync[rptItem];
	// A first turn steps on from what the pad does now rather than jumping somewhere else
	int32_t const current = value != 0 ? value : static_cast<int32_t>(repeatSyncLevel(rptItem));
	value = static_cast<uint8_t>(std::clamp<int32_t>(current + offset, SYNC_LEVEL_WHOLE, NUM_SYNC_VALUES - 1));
}

// Steps along the bar ladder, taking the nearest rung as the starting point
int32_t ScrubView::barLadderStep(int32_t bars, int32_t offset) {
	int32_t index = 0;
	while (index < kNumBarLadderSteps - 1 && kBarLadder[index] < bars) {
		index++;
	}
	return kBarLadder[std::clamp<int32_t>(index + offset, 0, kNumBarLadderSteps - 1)];
}

void ScrubView::changeLength(int32_t offset) {
	if (lenItem == 0) {
		currentSong->scrubResampleBars = static_cast<uint8_t>(barLadderStep(currentSong->scrubResampleBars, offset));
		return;
	}
	ScrubSlot& slot = currentSong->scrubSlots[slotEdit];
	if (slot.length <= 0) {
		return; // Nothing recorded there to stretch
	}
	// Shortening folds the later cuts back into the loop and lengthening leaves a gap, both of which the modulo in
	// Clip::processScrubEvents() does by itself. The events stay put, so turning back brings the pattern back.
	int64_t const bar = currentSong->getBarLength();
	int32_t const bars = std::max<int32_t>(1, static_cast<int32_t>((slot.length + bar / 2) / bar));
	slot.length = static_cast<int32_t>(std::min<int64_t>(barLadderStep(bars, offset) * bar, INT32_MAX));
}

void ScrubView::toggleClipRandom(Clip& clip) {
	clip.scrubRandomOn = !clip.scrubRandomOn;
	if (!clip.scrubRandomOn) {
		clip.scrubEndRandomPitch();
	}
	display->displayPopup(clip.scrubRandomOn ? "RANDOM" : "NO RANDOM");
}

void ScrubView::lockPad() {
	Clip* clip = clipForRow(selectedRow);
	if (clip == nullptr) {
		return;
	}
	if (clip->scrubToggleLock()) {
		display->displayPopup("LOCK");
	}
	else {
		display->displayPopup(clip->scrubRandomOn ? "FREE" : "NO RANDOM");
	}
}

// Straight into the param, as the usual way also updates the screen, which has no place in here. The screen's own pace
// of 15 ms would be heard as steps at the faster rates.
void ScrubView::renderMasterLfo() {
	if (fxOn == 0) {
		return;
	}
	bool const running = playbackHandler.isEitherClockActive();
	uint32_t timeInTick = 0;
	int64_t const tick = running ? playbackHandler.getActualSwungTickCount(&timeInTick) : 0;
	uint64_t const timePerTick = std::max<uint32_t>(playbackHandler.getTimePerInternalTick(), 1);
	UnpatchedParamSet* paramSet = currentSong->paramManager.getUnpatchedParamSet();

	for (int32_t i = 0; i < numFxUndo; i++) {
		FxUndo const& undo = fxUndo[i];
		if (undo.clip != nullptr || undo.param != kFxMacros[undo.macro].params[0].global
		    || (chainRamped & (1 << undo.macro))) {
			continue;
		}
		ScrubFx const& fx = currentSong->scrubFx[undo.macro];
		if (fx.lfoShape == LFO_OFF) {
			continue;
		}
		int32_t wave = 0;
		if (running) {
			int64_t const period = std::max<int64_t>(
			    currentSong->getSixteenthNoteLength() * kLfoRate32nds[kDefaultLfoRate + fx.lfoRate] / 2, 1);
			uint64_t const pos = static_cast<uint64_t>(tick % period) * timePerTick + timeInTick;
			uint32_t const phase = static_cast<uint32_t>((pos << 32) / (static_cast<uint64_t>(period) * timePerTick));
			switch (fx.lfoShape) {
			case LFO_SINE:
				wave = getSine(phase);
				break;
			case LFO_TRIANGLE:
				wave = getTriangle(phase);
				break;
			case LFO_SAW:
				wave = static_cast<int32_t>(phase + 2147483648u);
				break;
			case LFO_SQUARE:
				wave = getSquare(phase);
				break;
			default:
				if (lfoCycle[undo.macro] != tick / period) {
					lfoCycle[undo.macro] = tick / period;
					lfoHold[undo.macro] = static_cast<int32_t>(CONG);
				}
				wave = lfoHold[undo.macro];
				break;
			}
		}
		int64_t const value = static_cast<int64_t>(undo.target) + (wave / kMaxFxValue) * fx.lfoDepth;
		paramSet->params[undo.param].setCurrentValueBasicForSetup(
		    static_cast<int32_t>(std::clamp<int64_t>(value, INT32_MIN, INT32_MAX)));
	}
}

// What a learned MIDI command does to a macro. Momentary on purpose: a controller button that latched on a short
// press, the way the pads do, would be a surprise with no pad lit to show it.
void ScrubView::fxMacroFromMidi(int32_t macro, bool on) {
	if (macro < 0 || macro >= kNumFxMacros) {
		return;
	}
	uint8_t const bit = 1 << macro;
	if (on) {
		fxLatched &= ~bit;
		if (!(fxOn & bit)) {
			pickFx(macro);
			fxMacroOn(macro);
		}
	}
	else if (fxOn & bit) {
		fxMacroOff(macro);
	}
	if (getCurrentUI() == this) {
		uiNeedsRendering(this);
		refreshDisplay();
	}
}

// A macro with a MIDI command learned sends it back out when its own pad is used, so a controller's lights can
// follow. Only the pad does this - echoing a macro that MIDI just triggered would feed straight back.
void ScrubView::sendFxMidi(int32_t macro, bool on) {
	if (!runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::ScrubFxMidiOut)) {
		return;
	}
	LearnedMIDI const& learned =
	    midiEngine.globalMIDICommands[util::to_underlying(GlobalMIDICommand::SCRUB_FX_1) + macro];
	if (learned.channelOrZone == MIDI_CHANNEL_NONE || learned.noteOrCC > 127) {
		return;
	}
	int32_t const channel = learned.channelOrZone;
	if (channel >= IS_A_CC && channel < IS_A_PC) {
		midiEngine.sendCC(this, channel - IS_A_CC, learned.noteOrCC, on ? 127 : 0, kMIDIOutputFilterNoMPE);
	}
	else if (channel < NUM_CHANNELS) {
		midiEngine.sendNote(this, on, learned.noteOrCC, on ? 127 : 0, channel, kMIDIOutputFilterNoMPE);
	}
}

void ScrubView::fxMacroPad(int32_t macro, bool on) {
	uint8_t const bit = 1 << macro;
	if (on) {
		pickFx(macro);
		if (fxLatched & bit) {
			fxMacroOff(macro);
		}
		else if (chainOn & bit) { // A press takes it over from the drop chain
			chainOn &= ~bit;
			chainRamped &= ~bit;
			fxLatched |= bit;
		}
		else {
			fxMacroOn(macro);
			fxPressTime[macro] = AudioEngine::audioSampleTimer;
		}
		sendFxMidi(macro, (fxOn & bit) != 0);
		return;
	}
	if (!(fxOn & bit) || (fxLatched & bit) || (chainOn & bit)) {
		return;
	}
	if (AudioEngine::audioSampleTimer - fxPressTime[macro] >= FlashStorage::holdTime) {
		fxMacroOff(macro);
	}
	else {
		fxLatched |= bit;
	}
	sendFxMidi(macro, (fxOn & bit) != 0);
}

// The pads' releases would go elsewhere once the view changes, so nothing can stay waiting for one.
void ScrubView::releaseHeldFx() {
	for (int32_t macro = 0; macro < kNumFxMacros; macro++) {
		if ((fxOn & (1 << macro)) && !(fxLatched & (1 << macro))) {
			fxMacroOff(macro);
		}
	}
	for (int32_t x = 0; x < kDisplayWidth; x++) {
		if (fxGridHeld[x] >= 0) {
			fxPad(x, fxGridHeld[x], false);
			fxGridHeld[x] = -1;
		}
	}
	if (gateOn && !gateLatched && !(chainOn & (1 << kChainGateBit))) {
		setGate(false);
	}
	releaseDrop();
}

void ScrubView::releaseAllFx() {
	for (int32_t macro = 0; macro < kNumFxMacros; macro++) {
		fxMacroOff(macro);
	}
}

// --- Trance gate -----------------------------------------------------------------------------------------------

void ScrubView::setGate(bool on) {
	gateOn = on;
	uint32_t const sixteenth = currentSong->getSixteenthNoteLength();
	AudioEngine::gatePattern = kGatePatterns[gatePatternIndex];
	AudioEngine::gateTicks =
	    on ? std::max<uint32_t>(sixteenth * kGateRateMultiply[gateRate] / kGateRateDivide[gateRate], 1) : 0;
}

void ScrubView::gatePad(bool on) {
	uint16_t const bit = 1 << kChainGateBit;
	if (on) {
		if (gateLatched) {
			gateLatched = false;
			setGate(false);
		}
		else if (chainOn & bit) {
			chainOn &= ~bit;
			gateLatched = true;
		}
		else {
			setGate(true);
			gatePressTime = AudioEngine::audioSampleTimer;
		}
		return;
	}
	if (!gateOn || gateLatched || (chainOn & bit)) {
		return;
	}
	if (AudioEngine::audioSampleTimer - gatePressTime >= FlashStorage::holdTime) {
		setGate(false);
	}
	else {
		gateLatched = true;
	}
}

// --- Drop chain ------------------------------------------------------------------------------------------------

void ScrubView::chainPad(int32_t bit) {
	fxChain ^= 1 << bit;
}

// What's already on stays out of it, and so carries on after the drop.
void ScrubView::chainStart(bool ramp) {
	uint16_t const before = chainOn;
	for (int32_t macro = 0; macro < kNumFxMacros; macro++) {
		if ((fxChain & (1 << macro)) && !(fxOn & (1 << macro))) {
			fxMacroOn(macro);
			chainOn |= 1 << macro;
		}
	}
	if ((fxChain & (1 << kChainGateBit)) && !gateOn) {
		setGate(true);
		chainOn |= 1 << kChainGateBit;
	}
	if (ramp) {
		chainRamped = chainOn & ~before & ~(1 << kChainGateBit);
		chainRampStart = nowTick();
		rampChain();
	}
}

// Params move at the screen's pace, which is plenty for a fade as they're smoothed on their way into the audio.
void ScrubView::rampChain() {
	int64_t const length = session.scrubDropAtTick - chainRampStart;
	if (chainRamped == 0 || length <= 0) {
		return;
	}
	int64_t const done = std::clamp<int64_t>(nowTick() - chainRampStart, 0, length);
	for (int32_t i = 0; i < numFxUndo; i++) {
		FxUndo const& undo = fxUndo[i];
		if (undo.param == kUndoModFx || !(chainRamped & (1 << undo.macro))) {
			continue;
		}
		char modelStackMemory[MODEL_STACK_MAX_SIZE];
		ModelStackWithAutoParam* modelStack = fxParamStack(undo.clip, undo.param, undo.patched, modelStackMemory);
		if (modelStack != nullptr && modelStack->autoParam != nullptr) {
			int64_t const distance = static_cast<int64_t>(undo.target) - undo.value;
			modelStack->autoParam->setCurrentValueInResponseToUserInput(
			    static_cast<int32_t>(undo.value + distance * done / length), modelStack, false);
		}
	}
}

void ScrubView::chainDrop() {
	session.scrubDropAtTick = -1;
	chainRamped = 0;
	for (int32_t macro = 0; macro < kNumFxMacros; macro++) {
		if (chainOn & (1 << macro)) {
			fxMacroOff(macro);
		}
	}
	if (chainOn & (1 << kChainGateBit)) {
		setGate(false);
	}
	chainOn = 0;
}

// --- Resample to loop ------------------------------------------------------------------------------------------

Clip* ScrubView::scrubRecordingClip() const {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		if (clip->scrubResampling) {
			return clip;
		}
	}
	return nullptr;
}

void ScrubView::abortScrubRecording(Clip& clip) {
	// The other tracks are armed to stop once the recording is under way, so an abort has to let them go again.
	// Only then: before that, arming belongs to whoever set it.
	bool const unarmOthers = clip.scrubStopOthers && clip.getCurrentlyRecordingLinearly();
	clip.armState = ArmState::OFF;
	session.launchSchedulingMightNeedCancelling();
	static_cast<AudioClip&>(clip).abortRecording();
	sessionView.removeClip(&clip);
	if (unarmOthers) {
		for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
			Clip* other = currentSong->sessionClips.getClipAtIndex(i);
			if (other->activeIfNoSolo) {
				other->cancelAnyArming();
			}
		}
		session.launchSchedulingMightNeedCancelling();
		session.armingChanged();
	}
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numClips() - kNumRows, 0));
}

// Launched by hand on the next bar, as going by the launch quantisation could mean waiting for the longest clip. From
// there on the session takes care of it, whether or not this view is still open.
// Resampling the master and looping an input are the same thing with a different source: a new audio clip of the
// length the LENGTH page sets, armed to the next bar. Returns the clip, or null if it couldn't start.
AudioClip* ScrubView::startScrubRecording() {
	if (!playbackHandler.isEitherClockActive() || playbackHandler.recording != RecordingMode::OFF
	    || session.launchEventAtSwungTickCount != 0) {
		display->displayPopup("BUSY");
		return nullptr;
	}

	int64_t const bar = currentSong->getBarLength();
	AudioClip* clip = sessionView.createScrubAudioClip(static_cast<int32_t>(bar * currentSong->scrubResampleBars));
	if (clip == nullptr) {
		return nullptr;
	}
	clip->scrubResampling = true; // Lets the recording begin without the record button

	int64_t const now = nowTick();
	session.armClipLowLevel(clip, ArmState::ON_NORMAL, false);
	session.scheduleLaunchTiming(now - now % bar + bar, 1, static_cast<int32_t>(bar));
	session.armingChanged();
	return clip;
}

void ScrubView::resamplePad() {
	if (Clip* running = scrubRecordingClip()) {
		abortScrubRecording(*running);
		return;
	}
	// Shift stops the other tracks when the loop takes over, instead of soloing over them
	bool const stopOthers = Buttons::isShiftButtonPressed();
	if (AudioClip* clip = startScrubRecording()) {
		static_cast<AudioOutput*>(clip->output)->inputChannel = AudioInputChannel::OUTPUT;
		clip->scrubStopOthers = stopOthers;
		loopRecording = false;
		if (stopOthers) {
			char const* text[2] = {"STOP", "STOP OTHERS"};
			display->displayPopup(text);
		}
	}
}

// The same, from the input instead of the master, and it stays as a loop of its own rather than taking over
void ScrubView::loopPad() {
	if (Clip* running = scrubRecordingClip()) {
		abortScrubRecording(*running);
		return;
	}
	if (AudioClip* clip = startScrubRecording()) {
		// It inherits the song's last input, as a clip made in song view does. Not the master, which would make it a
		// resample and solo itself, and not nothing, which would record silence.
		AudioOutput* output = static_cast<AudioOutput*>(clip->output);
		if (output->inputChannel == AudioInputChannel::OUTPUT || output->inputChannel <= AudioInputChannel::NONE) {
			output->inputChannel = AudioInputChannel::LEFT;
		}
		loopRecording = true;
	}
}

// --- Drop builder ----------------------------------------------------------------------------------------------

// Whether any clip of the drop lane is playing
bool ScrubView::dropLanePlaying() const {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		if (clip->scrubInDrop && isPlaying(*clip) && scrubbable(*clip)) {
			return true;
		}
	}
	return false;
}

// Session clip i if the drop builder should act on it: the clips of the drop lane while any of them plays, otherwise
// every playing clip. Choosing a track with the vertical encoder doesn't narrow it, and a lane that's gone quiet
// doesn't leave the pads doing nothing.
Clip* ScrubView::dropClip(int32_t index) const {
	Clip* clip = currentSong->sessionClips.getClipAtIndex(index);
	// Shift on a repeat pad narrows it to the track the vertical encoder picked
	bool const wanted = repeatTrackOnly ? clip == clipForRow(selectedRow) : (clip->scrubInDrop || !dropLanePlaying());
	return wanted && isPlaying(*clip) && scrubbable(*clip) ? clip : nullptr;
}

// What a beat repeat pad repeats, in ticks. A zero sync value means the rate the pad always had, so songs saved
// before the rates could be set sound the same and the song's tick magnitude needs no thought. The sync values
// themselves are read as everywhere else in the firmware: fixed ticks, named against the magnitude.
uint32_t ScrubView::repeatTicks(int32_t index) const {
	uint8_t const value = currentSong->scrubRepeatSync[index];
	if (value == 0) {
		return currentSong->getQuarterNoteLength() >> index;
	}
	uint32_t const ticks = uint32_t{3} << (SYNC_LEVEL_256TH - syncValueToSyncLevel(value));
	switch (syncValueToSyncType(value)) {
	case SYNC_TYPE_TRIPLET:
		return std::max<uint32_t>(ticks * 2 / 3, 1);
	case SYNC_TYPE_DOTTED:
		return ticks * 3 / 2;
	default:
		return ticks;
	}
}

// A beat repeat is a scrub loop measured in ticks rather than pads, which is why it works on any kind of clip. Loops
// stay on the start they grabbed, so each halving keeps repeating the same hit. With soon = false a new rate waits for
// the loop to come round, otherwise the next line of that rate will do.
void ScrubView::setRepeat(uint32_t rate, bool soon) {
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* clip = dropClip(i);
		if (clip == nullptr || static_cast<int32_t>(rate) >= clip->loopLength) {
			continue;
		}
		int32_t const length = static_cast<int32_t>(rate);
		int32_t const pos = static_cast<int32_t>(clip->getLivePos() % static_cast<uint32_t>(clip->loopLength));

		if (clip->scrub.repeatHeld && clip->scrub.loopStart >= 0) {
			int32_t const start = clip->scrub.loopStart;
			int32_t const end = std::min(start + length, clip->loopLength);
			if (soon && end < clip->scrub.loopEnd && pos >= start) {
				clip->setScrubLoop(start, std::min(start + ((pos - start) / length + 1) * length, clip->loopLength));
			}
			clip->scrub.pendingLoopEnd = end;
			continue;
		}

		int32_t const start = std::min(pos - pos % length, clip->loopLength - length);
		clip->scrub.jumpAtTick = -1;
		clip->scrub.pendingLoopEnd = -1;
		clip->scrub.repeatHeld = true;
		clip->setScrubLoop(start, start + length);
	}
}

// Works out what the drop pads held right now add up to. The song ran on underneath, so letting go of the last one
// lands every clip back on its place in the bar.
void ScrubView::settleDrop() {
	if (autoStage >= 0) {
		return;
	}
	int32_t const numClipsInSong = currentSong->sessionClips.getNumElements();
	bool const jumping = randomAllHeld || shuffleHeld; // Both keep every step jumping
	if (repeatsHeld != 0) {
		if (!jumping) {
			for (int32_t i = 0; i < numClipsInSong; i++) {
				Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
				clip->scrub.randomHeld = false;
				clip->scrub.shuffleHeld = false;
			}
		}
		chainStart(false);
		setRepeat(repeatTicks(repeatNow), true);
		return;
	}
	if (session.scrubDropAtTick < 0) {
		chainDrop();
	}
	for (int32_t i = 0; i < numClipsInSong; i++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		if (!clip->scrub.repeatHeld && !clip->scrub.randomHeld && !clip->scrub.shuffleHeld) {
			continue;
		}
		if (jumping) {
			clip->scrub.repeatHeld = false;
			clip->scrub.loopStart = -1;
			clip->scrub.loopEnd = -1;
			clip->scrub.pendingLoopEnd = -1;
			continue;
		}
		clip->clearScrub();
		if (playbackHandler.isEitherClockActive()) {
			session.reSyncClipToSongTicks(clip);
		}
	}
}

void ScrubView::releaseDrop() {
	repeatsHeld = 0;
	repeatNow = -1;
	repeatLatched = 0;
	repeatTrackOnly = false;
	lockHeld = false;
	randomAllHeld = false;
	shuffleHeld = false;
	autoStage = -1;
	session.scrubDropAtTick = -1;
	settleDrop();
	if (stutterHeld >= 0) {
		stutterPad(stutterHeld, false);
	}
}

void ScrubView::startAutoBuild() {
	if (autoStage >= 0 || !playbackHandler.isEitherClockActive()) {
		return;
	}
	// The stages are the repeat pads, so a build follows whatever rates they're set to
	int64_t const rate = repeatTicks(0);
	int64_t const now = nowTick();
	setRepeat(static_cast<uint32_t>(rate), false);
	autoStage = 0;
	autoStageEnd = now - now % rate + rate + kAutoCycles[0] * rate;
	session.scrubDropAtTick = autoStageEnd;
	for (int32_t stage = 1; stage < kNumRepeats; stage++) {
		session.scrubDropAtTick += kAutoCycles[stage] * repeatTicks(stage);
	}
	chainStart(true);
}

// Called far less often than the fastest repeat comes round, so all it does here is line up what the Clips will do at
// the end of the cycle they're in. That's two cycles ahead for the drop, which a Clip can take being told early.
void ScrubView::advanceAutoBuild() {
	if (autoStage < 0) {
		return;
	}
	int64_t const cycle = repeatTicks(autoStage);
	bool const lastStage = autoStage == kNumRepeats - 1;
	if (nowTick() < autoStageEnd - (lastStage ? cycle * 2 : cycle)) {
		return;
	}

	if (!lastStage) {
		autoStage++;
		uint32_t const rate = repeatTicks(autoStage);
		setRepeat(rate, false);
		autoStageEnd += static_cast<int64_t>(kAutoCycles[autoStage]) * rate;
		return;
	}

	autoStage = -1;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		Clip* clip = currentSong->sessionClips.getClipAtIndex(i);
		if (!clip->scrub.repeatHeld) {
			continue;
		}
		clip->scrub.repeatHeld = false;
		clip->scrub.randomHeld = false;
		clip->scrub.loopStart = -1;
		clip->scrub.loopEnd = -1;
		clip->scrub.pendingLoopEnd = -1;
		clip->scrubJump(clip->scrubGridPos(autoStageEnd), autoStageEnd);
	}
}

void ScrubView::stutterPad(int32_t x, bool on) {
	if (!on && stutterHeld != x) {
		return;
	}
	int32_t const row = kStutterGridRows[x - kStutterColumn];
	if (int32_t const column = performanceView.stutterColumn(); column >= 0) {
		fxPad(column, row, on); // The layout has a stutter column, so leave it to keep its own press state
	}
	else {
		// Nothing in the layout is the stutter param, which used to leave these two pads doing nothing at all
		if (encoderClip != nullptr) {
			view.setActiveModControllableTimelineCounter(currentSong);
		}
		performanceView.stutterOffGrid(row, on, stutterReturn);
		if (encoderClip != nullptr) {
			view.setActiveModControllableTimelineCounter(encoderClip);
		}
	}
	stutterHeld = on ? static_cast<int8_t>(x) : -1;
}

// Every playing clip jumps to the same place at each step, so they stay in phase with each other - where random all
// has each of them roll for itself. Momentary, like random all.
void ScrubView::shufflePad(bool on) {
	shuffleHeld = on;
	for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
		if (Clip* clip = dropClip(i)) {
			clip->scrub.shuffleHeld = on;
		}
	}
	if (on) {
		playbackHandler.expectEvent();
	}
	else {
		settleDrop();
	}
}

void ScrubView::dropPad(int32_t x, bool on) {
	if (x < kRepeatColumn + kNumRepeats) {
		int32_t const repeat = x - kRepeatColumn;
		uint8_t const bit = 1 << repeat;
		if (on) {
			if (repeatLatched & bit) { // A press on a latched pad lets it go, as the FX macros do
				repeatLatched &= ~bit;
				repeatsHeld &= ~bit;
				if (repeatNow == repeat) {
					repeatNow = repeatsHeld != 0 ? static_cast<int8_t>(std::countr_zero(repeatsHeld)) : -1;
				}
			}
			else {
				if (repeatsHeld == 0) { // The first pad of a press sets the target for the whole press
					repeatTrackOnly = Buttons::isShiftButtonPressed();
				}
				repeatsHeld |= bit;
				repeatNow = static_cast<int8_t>(repeat);
				repeatPressTime[repeat] = AudioEngine::audioSampleTimer;
			}
		}
		else if (!(repeatLatched & bit)) {
			// A quick tap latches, holding is momentary - the same threshold the FX macros use
			if (AudioEngine::audioSampleTimer - repeatPressTime[repeat] < FlashStorage::holdTime) {
				repeatLatched |= bit;
			}
			else {
				repeatsHeld &= ~bit;
				if (repeatNow == repeat) {
					repeatNow = repeatsHeld != 0 ? static_cast<int8_t>(std::countr_zero(repeatsHeld)) : -1;
				}
			}
		}
		settleDrop();
		if (repeatsHeld == 0) {
			repeatTrackOnly = false;
		}
	}
	else if (x == kAutoColumn) {
		if (on) {
			startAutoBuild();
		}
		else if (autoStage >= 0) {
			autoStage = -1;
			session.scrubDropAtTick = -1;
			settleDrop();
		}
	}
	else if (x == kRandomAllColumn) {
		if (on && Buttons::isShiftButtonPressed()) {
			lockHeld = true;
			lockPad();
			return;
		}
		if (!on && lockHeld) { // The release of that shift press, which must not settle the drop
			lockHeld = false;
			return;
		}
		randomAllHeld = on;
		if (on) {
			for (int32_t i = 0; i < currentSong->sessionClips.getNumElements(); i++) {
				if (Clip* clip = dropClip(i)) {
					clip->scrub.randomHeld = true;
				}
			}
			playbackHandler.expectEvent();
		}
		else {
			settleDrop();
		}
	}
	else {
		stutterPad(x, on);
	}
}

void ScrubView::showMenuLeds(bool on) {
	indicator_leds::setLedState(IndicatorLED::SCALE_MODE, on);
	indicator_leds::setLedState(IndicatorLED::CROSS_SCREEN_EDIT, on);
	showColumnLeds(on);
}

void ScrubView::showColumnLeds(bool on) {
	int32_t const column = menuPage == 1    ? static_cast<int32_t>(menuItem)
	                       : menuPage == 2  ? static_cast<int32_t>(randomItem)
	                       : menuPage == 3  ? static_cast<int32_t>(fxTarget)
	                       : menuPage == 4  ? static_cast<int32_t>(gateItem)
	                       : menuPage == 5  ? fillItem
	                       : menuPage == 6  ? fxItem
	                       : menuPage == 7  ? lfoItem
	                       : menuPage == 8  ? rndItem
	                       : menuPage == 9  ? diceItem
	                       : menuPage == 10 ? dlyItem
	                       : menuPage == 11 ? rptItem
	                                        : lenItem;
	indicator_leds::setLedState(IndicatorLED::SYNTH, on && column == 0);
	indicator_leds::setLedState(IndicatorLED::KIT, on && column == 1);
	indicator_leds::setLedState(IndicatorLED::MIDI, on && column == 2);
	indicator_leds::setLedState(IndicatorLED::CV, on && column == 3);
}

void ScrubView::pickMenuColumn(int32_t column) {
	if (menuPage == 3) {
		if (column != static_cast<int32_t>(fxTarget)) {
			releaseAllFx(); // What they changed is only known to the macros, which are about to act on something else
			fxTarget = static_cast<FxTarget>(column);
			uiNeedsRendering(this);
		}
	}
	else if (menuPage >= 5) {
		if (menuPage == 5 && column < 3) {
			fillItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 6 && column < kNumFxParams && kFxMacros[fxEdit].params[column].global >= 0) {
			fxItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 7 && column < 3) {
			lfoItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 8) {
			rndItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 9 && column < 3) {
			diceItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 10 && column < 2) {
			dlyItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 11) {
			rptItem = static_cast<uint8_t>(column);
		}
		else if (menuPage == 12 && column < 2) {
			lenItem = static_cast<uint8_t>(column);
		}
	}
	else if (menuPage == 2) {
		randomItem = static_cast<RandomItem>(column);
	}
	else if (column < 2) {
		if (menuPage == 1) {
			menuItem = static_cast<MenuItem>(column);
		}
		else {
			gateItem = static_cast<GateItem>(column);
		}
	}
	showColumnLeds(true);
	refreshDisplay();
}

// The white squares of song view would stay behind, as they aren't part of what's rendered here. Same mechanism, so
// they run on with each clip's own playhead.
void ScrubView::updateTickSquares() {
	uint8_t squares[kDisplayHeight];
	uint8_t tickColours[kDisplayHeight] = {};
	std::fill(std::begin(squares), std::end(squares), 255);
	if (!fxGrid) { // On SPEED too, running over the interval pads
		for (int32_t y = 0; y < kDisplayHeight; y++) {
			int32_t const row = rowForY(y);
			Clip* clip = row >= 0 ? clipForRow(row) : nullptr;
			if (clip != nullptr && isPlaying(*clip) && scrubbable(*clip)) {
				squares[y] = static_cast<uint8_t>(currentStep(*clip));
			}
		}
	}
	PadLEDs::setTickSquares(squares, tickColours);
}

// Save while holding a clip's row. removeClip() turns the two impossible cases down without a word, so they're said
// here rather than leaving the pad looking broken.
void ScrubView::deleteHeldClip() {
	Clip* clip = clipForRow(heldRow);
	if (clip == nullptr) {
		return;
	}
	if (clip->scrubResampling) {
		abortScrubRecording(*clip); // Still recording: that is what stopping it means
		heldRow = -1;
		return;
	}
	if (numClips() <= 1) {
		display->displayPopup("LAST");
		return;
	}
	if (clip == currentSong->getSyncScalingClip()) {
		display->displayPopup("SYNC");
		return;
	}
	heldStep[heldRow] = -1;
	heldRow = -1;
	sessionView.removeClip(clip);
	scroll = std::clamp<int32_t>(scroll, 0, std::max<int32_t>(numClips() - kNumRows, 0));
}

void ScrubView::exitView() {
	endRecording();
	releaseHeldFx();
	releaseAllFx();
	gateLatched = false;
	setGate(false);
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
		if (x == kLaunchColumn && y == kResetAllRow) {
			if (on && Buttons::isShiftButtonPressed()) {
				chainPad(kChainGateBit);
			}
			else {
				gatePad(on);
			}
			uiNeedsRendering(this);
			return ActionResult::DEALT_WITH;
		}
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
			if (Buttons::isShiftButtonPressed()) {
				toggleClipRandom(*clip);
			}
			else {
				resync(*clip);
			}
		}
		else {
			session.toggleClipStatus(clip, nullptr, Buttons::isShiftButtonPressed(), kInternalButtonPressLatency);
		}
	}
	else if (fxGrid) {
		fxGridHeld[x] = on ? static_cast<int8_t>(y) : -1;
		fxPad(x, y, on);
	}
	else if (y == kFxRow) {
		if (x < kNumFxMacros) {
			if (currentUIMode == UI_MODE_MIDI_LEARN) {
				view.scrubFxMidiLearnPadPressed(on, x);
			}
			else if (on && Buttons::isShiftButtonPressed()) {
				chainPad(x);
			}
			else {
				fxMacroPad(x, on);
			}
		}
		else {
			dropPad(x, on);
		}
	}
	else if (row >= 0) {
		if (on && isNewClipRow(row)) {
			newClipRow();
		}
		else if (on && Buttons::isShiftButtonPressed()) {
			pickEncoderClip(row);
		}
		else {
			trackRowPress(row, x, on);
		}
	}
	else if (y == kControlRow && x < kNumScrubSlots) {
		slotPress(x, on);
	}
	else if (y == kControlRow && x == kShuffleColumn) {
		shufflePad(on);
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
		else if (x == kResampleColumn) {
			resamplePad();
		}
		else if (x == kLoopColumn) {
			loopPad();
		}
		else if (x == kNewClipColumn) {
			newClipRow();
		}
	}

	uiNeedsRendering(this);
	refreshDisplay();
	return ActionResult::DEALT_WITH;
}

// One row's CUT gesture, shared by its pads and by MIDI: a press cuts, a second one held makes a loop of the range
// (keeping the first held, so a third can change it), the same one twice quickly loops that step, and a plain cut
// clears the loop again. The two ways share the row's held state on purpose - a held note plus a pad is one range.
void ScrubView::cutGesture(int32_t row, int32_t step, bool on) {
	Clip* clip = clipForRow(row);
	if (clip == nullptr || !scrubbable(*clip)) {
		return;
	}
	if (!on) {
		if (heldStep[row] == step) {
			heldStep[row] = -1;
		}
		return;
	}
	if (!isPlaying(*clip)) {
		return;
	}
	if (heldStep[row] >= 0 && heldStep[row] != step) {
		loop(*clip, heldStep[row], step);
		return;
	}
	uint32_t const now = AudioEngine::audioSampleTimer;
	if (lastTapStep[row] == step && now - lastTapTime[row] < kDoubleTapSamples) {
		lastTapStep[row] = -1;
		loop(*clip, step, step);
	}
	else {
		lastTapStep[row] = static_cast<int8_t>(step);
		lastTapTime[row] = now;
		cut(*clip, step);
	}
	heldStep[row] = static_cast<int8_t>(step);
}

// Velocity scales between silence and the level the track already has, so a hit is never louder than what was mixed.
// It stays until the next hit, and a resync puts the original back.
void ScrubView::levelFromVelocity(Clip& clip, int32_t velocity) {
	bool const isSynth = clip.output != nullptr && clip.output->type == OutputType::SYNTH;
	int32_t const id = isSynth ? params::GLOBAL_VOLUME_POST_FX : params::UNPATCHED_VOLUME;
	char modelStackMemory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* modelStack = fxParamStack(&clip, id, isSynth, modelStackMemory);
	if (modelStack == nullptr || modelStack->autoParam == nullptr) {
		return;
	}
	if (clip.scrubLevelBefore == Clip::kScrubLevelUntouched) {
		clip.scrubLevelBefore = modelStack->autoParam->getCurrentValue();
	}
	int32_t const full = modelStack->paramCollection->paramValueToKnobPos(clip.scrubLevelBefore, modelStack);
	int32_t const knob = (full + kKnobPosOffset) * velocity / kMaxMIDIValue - kKnobPosOffset;
	modelStack->autoParam->setCurrentValueInResponseToUserInput(
	    modelStack->paramCollection->knobPosToParamValue(knob, modelStack), modelStack, false);
}

void ScrubView::restoreLevel(Clip& clip) {
	if (clip.scrubLevelBefore == Clip::kScrubLevelUntouched) {
		return;
	}
	bool const isSynth = clip.output != nullptr && clip.output->type == OutputType::SYNTH;
	int32_t const id = isSynth ? params::GLOBAL_VOLUME_POST_FX : params::UNPATCHED_VOLUME;
	char modelStackMemory[MODEL_STACK_MAX_SIZE];
	ModelStackWithAutoParam* modelStack = fxParamStack(&clip, id, isSynth, modelStackMemory);
	if (modelStack != nullptr && modelStack->autoParam != nullptr) {
		modelStack->autoParam->setCurrentValueInResponseToUserInput(clip.scrubLevelBefore, modelStack, false);
	}
	clip.scrubLevelBefore = Clip::kScrubLevelUntouched;
}

// A note from the learned channel, taken as a cell of the chosen track. Returns whether it was ours, which decides
// whether anything else still gets to see it - so only the sixteen are claimed.
bool ScrubView::cutFromMidi(MIDICable& cable, int32_t channel, int32_t note, int32_t velocity, bool on) {
	LearnedMIDI& learned = midiEngine.globalMIDICommands[util::to_underlying(GlobalMIDICommand::SCRUB_CUT)];
	if (!learned.containsSomething() || !learned.equalsChannelOrZone(&cable, channel)) {
		return false;
	}
	int32_t const base = learned.noteOrCC > kMaxMIDIValue ? 0 : learned.noteOrCC;
	int32_t const step = note - base;
	if (step < 0 || step >= kSteps) {
		return false; // Outside the sixteen, so it stays whoever else's note it was
	}
	if (Clip* clip = clipForRow(selectedRow)) {
		if (on && velocity > 0) {
			levelFromVelocity(*clip, velocity);
		}
		// No page check: away from the view there is no page, so a note always means a cut
		cutGesture(selectedRow, step, on);
		if (getCurrentUI() == this) {
			uiNeedsRendering(this);
			refreshDisplay();
		}
	}
	return true;
}

void ScrubView::trackRowPress(int32_t row, int32_t x, bool on) {
	if (!on) {
		if (heldStep[row] == x) {
			heldStep[row] = -1;
		}
		if (heldRow == row) {
			heldRow = -1;
		}
		return;
	}
	heldRow = static_cast<int8_t>(row);

	Clip* clip = clipForRow(row);
	if (clip == nullptr || !scrubbable(*clip)) {
		return;
	}
	selectedRow = row;

	if (page == Page::CUT) {
		cutGesture(row, x, true);
		return;
	}

	if (x == kReverseColumn) {
		if (AudioClip* audioClip = asAudio(clip)) {
			audioClip->setReversedLive(!audioClip->sampleControls.reversed);
			captureEvent(*clip, ScrubEventKind::REVERSE, 0, 0, nowTick());
		}
	}
	else if (x >= kFirstIntervalColumn && x < kFirstIntervalColumn + kNumIntervals) {
		int32_t const semitones = kIntervals[x - kFirstIntervalColumn];
		clip->scrubSetPitch(semitones);
		captureEvent(*clip, ScrubEventKind::TRANSPOSE, semitones, 0, nowTick());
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
	// Song leaves too, so that back keeps its usual meaning in the view underneath
	if (b == SESSION_VIEW) {
		if (on) {
			exitView();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == KEYBOARD) {
		if (on) {
			releaseHeldFx();
			fxGrid = !fxGrid;
			indicator_leds::setLedState(IndicatorLED::KEYBOARD, fxGrid);
			uiNeedsRendering(this);
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SCALE_MODE || b == CROSS_SCREEN_EDIT) {
		if (on) {
			menuPage =
			    b == SCALE_MODE ? (menuPage + kNumMenuPages - 2) % kNumMenuPages + 1 : menuPage % kNumMenuPages + 1;
			showColumnLeds(true);
			refreshDisplay();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SYNTH || b == KIT || b == MIDI || b == CV) {
		if (on) {
			pickMenuColumn(b == SYNTH ? 0 : b == KIT ? 1 : b == MIDI ? 2 : 3);
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SELECT_ENC) {
		return ActionResult::DEALT_WITH;
	}
	if (b == Y_ENC) {
		if (on) {
			if (Buttons::isShiftButtonPressed()) {
				emptyDropLane();
			}
			else {
				pickMaster();
			}
			uiNeedsRendering(this);
			refreshDisplay();
		}
		return ActionResult::DEALT_WITH;
	}
	if (b == SAVE && heldRow >= 0 && heldSlot < 0) {
		if (on) {
			deleteHeldClip();
			uiNeedsRendering(this);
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
	// What song view has from the root UI, which is only asked by the views that pass these on
	if (b == TAP_TEMPO
	    || (b == SYNC_SCALING
	        && runtimeFeatureSettings.get(RuntimeFeatureSettingType::SyncScalingAction)
	               == RuntimeFeatureStateSyncScalingAction::Fill)) {
		return view.buttonAction(b, on, inCardRoutine);
	}
	// Play, record, tempo, shift etc. keep their global behaviour.
	return ActionResult::NOT_DEALT_WITH;
}

void ScrubView::changeFill(int32_t offset) {
	Song& song = *currentSong;
	if (fillItem == 0) {
		song.scrubFillOn = !song.scrubFillOn;
	}
	else if (fillItem == 1) {
		song.scrubFillEvery = static_cast<uint8_t>(std::clamp<int32_t>(song.scrubFillEvery + offset, 1, kMaxFillBars));
		song.scrubFillFor = std::min(song.scrubFillFor, song.scrubFillEvery);
	}
	else {
		song.scrubFillFor =
		    static_cast<uint8_t>(std::clamp<int32_t>(song.scrubFillFor + offset, 1, song.scrubFillEvery));
	}
	playbackHandler.expectEvent();
}

void ScrubView::selectEncoderAction(int8_t offset) {
	if (menuPage == 10) {
		changeDelaySync(offset);
		refreshDisplay();
		return;
	}
	if (menuPage == 11) {
		changeRepeatSync(offset);
		refreshDisplay();
		return;
	}
	if (menuPage == 12) {
		changeLength(offset);
		refreshDisplay();
		return;
	}
	if (menuPage >= 5) {
		if (menuPage == 5) {
			changeFill(offset);
		}
		else if (menuPage == 6) {
			changeFxValue(offset);
		}
		else if (menuPage == 7) {
			changeLfo(offset);
		}
		else {
			changeRandom(offset);
		}
		refreshDisplay();
		return;
	}
	if (menuPage == 4) {
		if (gateItem == GateItem::RATE) {
			gateRate = static_cast<uint8_t>((gateRate + offset % kNumGateRates + kNumGateRates) % kNumGateRates);
		}
		else {
			gatePatternIndex = static_cast<uint8_t>((gatePatternIndex + offset % kNumGatePatterns + kNumGatePatterns)
			                                        % kNumGatePatterns);
		}
		if (gateOn) {
			setGate(true);
		}
		refreshDisplay();
		return;
	}
	if (menuPage == 3) {
		int32_t const n = static_cast<int32_t>(FxTarget::NUM);
		pickMenuColumn((static_cast<int32_t>(fxTarget) + offset % n + n) % n);
		return;
	}
	if (menuPage == 2) {
		changeRandom(offset);
		uiNeedsRendering(this);
		refreshDisplay();
		return;
	}
	if (menuItem == MenuItem::SEQUENCE_LENGTH) {
		currentSong->scrubSeqLength = static_cast<uint8_t>(
		    (currentSong->scrubSeqLength + offset % kNumSeqLengths + kNumSeqLengths) % kNumSeqLengths);
		refreshDisplay();
		return;
	}
	int32_t const n = static_cast<int32_t>(Quantize::NUM);
	quantize = static_cast<Quantize>((static_cast<int32_t>(quantize) + offset % n + n) % n);
	refreshDisplay();
}

// Steps through the clips, round from the last to the first, and the window follows
ActionResult ScrubView::verticalEncoderAction(int32_t offset, bool inCardRoutine) {
	int32_t const n = numClips();
	if (n == 0 || offset == 0) {
		return ActionResult::DEALT_WITH;
	}
	int32_t const index = ((scroll + selectedRow + offset) % n + n) % n;
	int32_t newScroll = scroll;
	if (index < newScroll) {
		newScroll = index;
	}
	else if (index >= newScroll + kNumRows) {
		newScroll = index - kNumRows + 1;
	}
	if (newScroll != scroll) {
		scroll = newScroll;
		std::fill(std::begin(heldStep), std::end(heldStep), -1);
		std::fill(std::begin(lastTapStep), std::end(lastTapStep), -1);
	}
	selectClip(index - scroll);
	uiNeedsRendering(this);
	refreshDisplay();
	return ActionResult::DEALT_WITH;
}

// --- Display ---------------------------------------------------------------------------------------------------

namespace {
constexpr const char* kQuantNames[] = {"OFF", "1/16", "1/8", "1/4", "BAR"};
constexpr const char* kQuantShort[] = {"QOFF", "Q16", "Q8", "Q4", "QBAR"};
constexpr const char* kFxTargetNames[] = {"SYNTH", "KIT", "AUDIO", "MASTER"};
constexpr const char* kFxTargetShort[] = {"SYN", "KIT", "AUD", "MAST"};
constexpr const char* kGateRateNames[] = {"1/8", "1/16", "1/32"};
constexpr const char* kGateRateShort[] = {"G8", "G16", "G32"};
constexpr const char* kGatePatternNames[] = {"STRAIGHT", "TRANCE", "OFFBEAT", "DOTTED"};
constexpr const char* kGatePatternShort[] = {"STRT", "TRNC", "OFFB", "DOTT"};
constexpr const char* kSeqLengthNames[kNumSeqLengths] = {"BARS", "FREE", "1BAR", "2BAR", "4BAR", "8BAR", "16B", "32B"};
constexpr const char* kFxNames[kNumFxMacros] = {"LOW-PASS", "HIGH-PASS", "DUB DELAY", "REVERB",
                                                "GRAIN",    "LO-FI",     "FLANGER",   "PHASER"};
constexpr const char* kFxValueNames[kNumFxMacros][kNumFxParams] = {
    {"FREQ", "RES", "", ""},       {"FREQ", "RES", "", ""},        {"AMOUNT", "RATE", "", ""},
    {"SEND", "", "", ""},          {"MIX", "RATE", "RND", "DENS"}, {"AMOUNT", "", "", ""},
    {"DEPTH", "RATE", "FDBK", ""}, {"DEPTH", "RATE", "FDBK", ""},
};
constexpr const char* kLfoShapeNames[LFO_NUM_SHAPES] = {"OFF", "SINE", "TRI", "SAW", "SQR", "S+H"};
constexpr const char* kLfoRateNames[kNumLfoRates] = {"4BAR", "2BAR", "1BAR", "1/2", "1/4", "1/8", "1/16", "1/32"};
constexpr const char* kRandomStepNames[Clip::kNumRandomSteps] = {"C/16", "1/16", "1/8", "1/4"};
constexpr const char* kRandomStepShort[Clip::kNumRandomSteps] = {"C16", "S16", "S8", "S4"};
constexpr const char* kRetrigRateNames[Clip::kNumRetrigRates] = {"1/16", "1/32", "1/64", "MIX"};
constexpr const char* kRetrigRateShort[Clip::kNumRetrigRates] = {"R16", "R32", "R64", "RMIX"};
constexpr const char* kPitchRangeNames[Clip::kNumPitchRanges] = {"+-2", "+-7", "+-12", "OCT"};
constexpr const char* kPitchRangeShort[Clip::kNumPitchRanges] = {"P2", "P7", "P12", "POCT"};
constexpr const char* kRampNames[Clip::kNumRetrigRamps] = {"OFF", "UP", "DOWN"};
constexpr const char* kRampShort[Clip::kNumRetrigRamps] = {"ROFF", "RUP", "RDN"};
constexpr const char* kLockNames[Clip::kNumLockLengths] = {"1BAR", "2BAR", "4BAR"};
constexpr const char* kLockShort[Clip::kNumLockLengths] = {"L1", "L2", "L4"};
} // namespace

void ScrubView::drawPageNumber(deluge::hid::display::oled_canvas::Canvas& canvas, int32_t page, int32_t y) {
	if (y < 0) {
		y = OLED_MAIN_TOPMOST_PIXEL + 1;
	}
	char line[8];
	snprintf(line, sizeof(line), "%d/%d", static_cast<int>(page), static_cast<int>(kNumMenuPages));
	canvas.drawStringAlignRight(line, y, kTextSpacingX, kTextSpacingY);
}

void ScrubView::refreshDisplay() {
	if (getCurrentUI() != this) {
		return;
	}
	if (display->haveOLED()) {
		renderUIsForOled();
		return;
	}
	if (menuPage == 10) {
		Delay const& delay = fxModControllable(nullptr)->delay;
		if (dlyItem == 0) {
			display->setText(kSyncTypeNames[syncTypeIndex(delay.syncType)]);
		}
		else {
			DEF_STACK_STRING_BUF(time, 12);
			syncValueToStringForHorzMenuLabel(delay.syncType, delay.syncLevel, time,
			                                  currentSong->getInputTickMagnitude());
			display->setText(time.c_str());
		}
		return;
	}
	if (menuPage == 11) {
		DEF_STACK_STRING_BUF(rate, 12);
		repeatRateName(rptItem, rate);
		display->setText(rate.c_str());
		return;
	}
	if (menuPage == 12) {
		char text[6];
		if (lenItem == 0) {
			snprintf(text, sizeof(text), "R%d", static_cast<int>(currentSong->scrubResampleBars));
		}
		else {
			ScrubSlot const& slot = currentSong->scrubSlots[slotEdit];
			int64_t const bar = std::max<int64_t>(currentSong->getBarLength(), 1);
			if (slot.length > 0) {
				snprintf(text, sizeof(text), "S%d", static_cast<int>((slot.length + bar / 2) / bar));
			}
			else {
				snprintf(text, sizeof(text), "----");
			}
		}
		display->setText(text);
		return;
	}
	if (menuPage >= 5) {
		ScrubFx const& fx = currentSong->scrubFx[fxEdit];
		char text[6];
		if (menuPage == 5) {
			if (fillItem == 0) {
				snprintf(text, sizeof(text), "%s", currentSong->scrubFillOn ? "FON" : "FOFF");
			}
			else {
				snprintf(text, sizeof(text), "%c%d", fillItem == 1 ? 'E' : 'F',
				         fillItem == 1 ? currentSong->scrubFillEvery : currentSong->scrubFillFor);
			}
		}
		else if (menuPage == 6) {
			snprintf(text, sizeof(text), "%d", static_cast<int>(knobToFxValue(fxKnob(fxEdit, fxItem))));
		}
		else if (menuPage == 8) {
			Clip const* clip = clipForRow(selectedRow);
			if (clip != nullptr && rndItem == 3) {
				snprintf(text, sizeof(text), "V%d", static_cast<int>(clip->scrubRevChance));
			}
			else {
				snprintf(text, sizeof(text), "%s",
				         clip == nullptr ? "----"
				         : rndItem == 0  ? kRandomStepShort[clip->scrubRandomStep]
				         : rndItem == 1  ? kRetrigRateShort[clip->scrubRetrigRate]
				                         : kPitchRangeShort[clip->scrubPitchRange]);
			}
		}
		else if (menuPage == 9) {
			Clip const* clip = clipForRow(selectedRow);
			snprintf(text, sizeof(text), "%s",
			         clip == nullptr ? "----"
			         : diceItem == 0 ? kRampShort[clip->scrubRetrigRamp]
			         : diceItem == 1 ? (clip->scrubPitchInKey ? "KEY" : "CHR")
			                         : kLockShort[clip->scrubLockBars]);
		}
		else if (lfoItem == 0) {
			snprintf(text, sizeof(text), "%s", kLfoShapeNames[fx.lfoShape]);
		}
		else if (lfoItem == 1) {
			snprintf(text, sizeof(text), "%s", kLfoRateNames[kDefaultLfoRate + fx.lfoRate]);
		}
		else {
			snprintf(text, sizeof(text), "%d", static_cast<int>(fx.lfoDepth));
		}
		display->setText(text);
		return;
	}
	if (menuPage == 4) {
		display->setText(gateItem == GateItem::RATE ? kGateRateShort[gateRate] : kGatePatternShort[gatePatternIndex]);
		return;
	}
	if (menuPage == 3) {
		display->setText(kFxTargetShort[static_cast<int32_t>(fxTarget)]);
		return;
	}
	if (menuPage == 2) {
		Clip const* clip = clipForRow(selectedRow);
		char text[5] = "----";
		if (clip != nullptr && randomItem == RandomItem::MODE) {
			snprintf(text, sizeof(text), "%s", clip->scrubRandomOn ? "RND" : "ROFF");
		}
		else if (clip != nullptr) {
			int32_t const value = randomItem == RandomItem::CHANCE   ? clip->scrubRandomChance
			                      : randomItem == RandomItem::RETRIG ? clip->scrubRetrigChance
			                                                         : clip->scrubPitchChance;
			snprintf(text, sizeof(text), "%c%d", "SRP"[static_cast<int32_t>(randomItem) - 1], static_cast<int>(value));
		}
		display->setText(text);
		return;
	}
	if (menuItem == MenuItem::SEQUENCE_LENGTH) {
		display->setText(kSeqLengthNames[currentSong->scrubSeqLength]);
		return;
	}
	display->setText(kQuantShort[static_cast<int32_t>(quantize)]);
}

[[nodiscard]] static char const* randomTitle(Clip const* clip, char const* name, char (&title)[24]) {
	snprintf(title, sizeof(title), "%s %.8s", name,
	         (clip != nullptr && clip->output != nullptr) ? clip->output->name.get() : "");
	return title;
}

void ScrubView::renderRandomPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Clip* clip = clipForRow(selectedRow);
	char title[24];
	char text[3][8] = {};
	char const* const values[] = {clip != nullptr && clip->scrubRandomOn ? "ON" : "OFF", text[0], text[1], text[2]};
	if (clip != nullptr) {
		snprintf(text[0], sizeof(text[0]), "%d%%", static_cast<int>(clip->scrubRandomChance));
		snprintf(text[1], sizeof(text[1]), "%d%%", static_cast<int>(clip->scrubRetrigChance));
		snprintf(text[2], sizeof(text[2]), "%d%%", static_cast<int>(clip->scrubPitchChance));
	}
	char const* const labels[] = {"MODE", "SHUF", "RTRG", "PTCH"};
	renderColumns(canvas, randomTitle(clip, "RANDOM", title), 2, values, labels, static_cast<int32_t>(randomItem),
	              clip != nullptr ? 4 : 0);
}

void ScrubView::renderRandomMorePage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Clip* clip = clipForRow(selectedRow);
	char title[24];
	char rev[8] = {};
	if (clip != nullptr) {
		snprintf(rev, sizeof(rev), "%d%%", static_cast<int>(clip->scrubRevChance));
	}
	char const* const values[] = {
	    clip != nullptr ? kRandomStepNames[clip->scrubRandomStep] : "",
	    clip != nullptr ? kRetrigRateNames[clip->scrubRetrigRate] : "",
	    clip != nullptr ? kPitchRangeNames[clip->scrubPitchRange] : "",
	    rev,
	};
	char const* const labels[] = {"STEP", "RATE", "RANGE", "REV"};
	renderColumns(canvas, randomTitle(clip, "RND+", title), 8, values, labels, rndItem, clip != nullptr ? 4 : 0);
}

void ScrubView::renderDicePage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Clip* clip = clipForRow(selectedRow);
	char title[24];
	char const* const values[] = {
	    clip != nullptr ? kRampNames[clip->scrubRetrigRamp] : "",
	    clip != nullptr ? (clip->scrubPitchInKey ? "KEY" : "CHROM") : "",
	    clip != nullptr ? kLockNames[clip->scrubLockBars] : "",
	};
	char const* const labels[] = {"RAMP", "PITCH", "LOCK"};
	renderColumns(canvas, randomTitle(clip, clip != nullptr && clip->scrubLocked() ? "DICE*" : "DICE", title), 9,
	              values, labels, diceItem, clip != nullptr ? 3 : 0);
}

void ScrubView::renderFxTargetPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	int32_t const titleY = OLED_MAIN_TOPMOST_PIXEL + 1;
	canvas.drawString("FX TARGET", 0, titleY, kTextSpacingX, kTextSpacingY);
	drawPageNumber(canvas, 3);

	constexpr int32_t baseY = 14 + OLED_MAIN_TOPMOST_PIXEL;
	constexpr int32_t columnWidth = OLED_MAIN_WIDTH_PIXELS / 4;
	for (int32_t i = 0; i < static_cast<int32_t>(FxTarget::NUM); i++) {
		int32_t const x = i * columnWidth;
		canvas.drawStringCentered(kFxTargetNames[i], x, baseY + 2, kTextSpacingX, kTextSpacingY, columnWidth);
		if (static_cast<int32_t>(fxTarget) == i) {
			canvas.invertAreaRounded(x + 1, columnWidth - 3, baseY + 2, baseY + 2 + kTextSpacingY - 1);
		}
	}
}

void ScrubView::renderDelaySyncPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Delay const& delay = fxModControllable(nullptr)->delay;
	DEF_STACK_STRING_BUF(time, 12);
	syncValueToStringForHorzMenuLabel(delay.syncType, delay.syncLevel, time, currentSong->getInputTickMagnitude());
	char const* const values[] = {kSyncTypeNames[syncTypeIndex(delay.syncType)], time.c_str(), ""};
	char const* const labels[] = {"TYPE", "TIME", ""};
	renderColumns(canvas, "DUB DELAY SYNC", 10, values, labels, dlyItem, 2);
}

void ScrubView::renderRepeatPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	DEF_STACK_STRING_BUF(rate0, 12);
	DEF_STACK_STRING_BUF(rate1, 12);
	DEF_STACK_STRING_BUF(rate2, 12);
	DEF_STACK_STRING_BUF(rate3, 12);
	StringBuf* rates[kNumRepeats] = {&rate0, &rate1, &rate2, &rate3};
	for (int32_t i = 0; i < kNumRepeats; i++) {
		repeatRateName(i, *rates[i]);
	}
	char const* const values[] = {rate0.c_str(), rate1.c_str(), rate2.c_str(), rate3.c_str()};
	char const* const labels[] = {"RPT1", "RPT2", "RPT3", "RPT4"};
	renderColumns(canvas, "BEAT REPEAT", 11, values, labels, rptItem, kNumRepeats);
}

void ScrubView::renderLengthPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	char resample[8];
	snprintf(resample, sizeof(resample), "%dB", static_cast<int>(currentSong->scrubResampleBars));
	char sequence[8] = "----";
	ScrubSlot const& slot = currentSong->scrubSlots[slotEdit];
	if (slot.length > 0) {
		int64_t const bar = std::max<int64_t>(currentSong->getBarLength(), 1);
		snprintf(sequence, sizeof(sequence), "%dB", static_cast<int>((slot.length + bar / 2) / bar));
	}
	char const* const values[] = {resample, sequence, ""};
	char const* const labels[] = {"RSMP", "SEQ", ""};
	char title[24];
	snprintf(title, sizeof(title), "LENGTH  SEQ%d", static_cast<int>(slotEdit + 1));
	renderColumns(canvas, title, 12, values, labels, lenItem, 2);
}

void ScrubView::renderGatePage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	int32_t const titleY = OLED_MAIN_TOPMOST_PIXEL + 1;
	canvas.drawString("TRANCE GATE", 0, titleY, kTextSpacingX, kTextSpacingY);
	drawPageNumber(canvas, 4);

	constexpr int32_t baseY = 14 + OLED_MAIN_TOPMOST_PIXEL;
	constexpr int32_t boxHeight = 25;
	constexpr int32_t columnWidth = OLED_MAIN_WIDTH_PIXELS / 4;
	int32_t const labelY = baseY + boxHeight - kTextSpacingY;

	char const* const values[] = {kGateRateNames[gateRate], kGatePatternShort[gatePatternIndex]};
	char const* const labels[] = {"RATE", "PATTERN"};
	for (int32_t i = 0; i < 2; i++) {
		int32_t const x = i * columnWidth;
		canvas.drawStringCentered(values[i], x, baseY + 2, kTextSpacingX, kTextSpacingY, columnWidth);
		canvas.drawStringCentered(labels[i], x, labelY, kTextSpacingX, kTextSpacingY, columnWidth);
		if (static_cast<int32_t>(gateItem) == i) {
			canvas.invertAreaRounded(x + 1, columnWidth - 3, labelY, labelY + kTextSpacingY - 1);
		}
	}
	canvas.drawStringAlignRight(kGatePatternNames[gatePatternIndex], baseY + 2, kTextSpacingX, kTextSpacingY);
}

// Columns under the buttons that pick them. An empty label leaves its column out.
void ScrubView::renderColumns(deluge::hid::display::oled_canvas::Canvas& canvas, char const* title, int32_t pageNumber,
                              char const* const* values, char const* const* labels, int32_t selected,
                              int32_t numColumns) {
	int32_t const titleY = OLED_MAIN_TOPMOST_PIXEL + 1;
	canvas.drawString(title, 0, titleY, kTextSpacingX, kTextSpacingY);
	drawPageNumber(canvas, pageNumber);

	constexpr int32_t baseY = 14 + OLED_MAIN_TOPMOST_PIXEL;
	constexpr int32_t boxHeight = 25;
	constexpr int32_t columnWidth = OLED_MAIN_WIDTH_PIXELS / 4;
	int32_t const labelY = baseY + boxHeight - kTextSpacingY;
	for (int32_t i = 0; i < numColumns; i++) {
		if (labels[i][0] == 0) {
			continue;
		}
		int32_t const x = i * columnWidth;
		canvas.drawStringCentered(values[i], x, baseY + 2, kTextSpacingX, kTextSpacingY, columnWidth);
		canvas.drawStringCentered(labels[i], x, labelY, kTextSpacingX, kTextSpacingY, columnWidth);
		if (selected == i) {
			canvas.invertAreaRounded(x + 1, columnWidth - 3, labelY, labelY + kTextSpacingY - 1);
		}
	}
}

void ScrubView::renderFillPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	char every[8];
	char length[8];
	snprintf(every, sizeof(every), "%d", static_cast<int>(currentSong->scrubFillEvery));
	snprintf(length, sizeof(length), "%d", static_cast<int>(currentSong->scrubFillFor));
	char const* const values[] = {currentSong->scrubFillOn ? "ON" : "OFF", every, length};
	char const* const labels[] = {"AUTO", "EVERY", "FOR"};
	renderColumns(canvas, "AUTO FILL", 5, values, labels, fillItem);
}

void ScrubView::renderFxPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	char text[kNumFxParams][8];
	char const* values[kNumFxParams];
	for (int32_t i = 0; i < kNumFxParams; i++) {
		snprintf(text[i], sizeof(text[i]), "%d", static_cast<int>(knobToFxValue(fxKnob(fxEdit, i))));
		values[i] = text[i];
	}
	renderColumns(canvas, kFxNames[fxEdit], 6, values, kFxValueNames[fxEdit], fxItem, kNumFxParams);
}

void ScrubView::renderLfoPage(deluge::hid::display::oled_canvas::Canvas& canvas) {
	ScrubFx const& fx = currentSong->scrubFx[fxEdit];
	char depth[8];
	snprintf(depth, sizeof(depth), "%d", static_cast<int>(fx.lfoDepth));
	char const* const values[] = {kLfoShapeNames[fx.lfoShape], kLfoRateNames[kDefaultLfoRate + fx.lfoRate], depth};
	char const* const labels[] = {"SHAPE", "RATE", "DEPTH"};
	char title[20];
	snprintf(title, sizeof(title), "LFO %s", kFxNames[fxEdit]);
	renderColumns(canvas, title, 7, values, labels, lfoItem);
}

void ScrubView::renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) {
	if (menuPage == 10) {
		renderDelaySyncPage(canvas);
		return;
	}
	if (menuPage == 11) {
		renderRepeatPage(canvas);
		return;
	}
	if (menuPage == 12) {
		renderLengthPage(canvas);
		return;
	}
	if (menuPage >= 5) {
		if (menuPage == 5) {
			renderFillPage(canvas);
		}
		else if (menuPage == 6) {
			renderFxPage(canvas);
		}
		else if (menuPage == 7) {
			renderLfoPage(canvas);
		}
		else if (menuPage == 8) {
			renderRandomMorePage(canvas);
		}
		else {
			renderDicePage(canvas);
		}
		return;
	}
	if (menuPage == 4) {
		renderGatePage(canvas);
		return;
	}
	if (menuPage == 2) {
		renderRandomPage(canvas);
		return;
	}
	if (menuPage == 3) {
		renderFxTargetPage(canvas);
		return;
	}

	Clip* clip = clipForRow(selectedRow);
	char line[32];
	int32_t y = OLED_MAIN_TOPMOST_PIXEL + 2;

	drawPageNumber(canvas, 1, y);

	snprintf(line, sizeof(line), "SCRUB  %d/%d  %s", static_cast<int>(scroll + selectedRow + 1),
	         static_cast<int>(numClips()), page == Page::CUT ? "CUT" : "SPEED");
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	if (clip != nullptr) {
		char const* name = clip->output != nullptr ? clip->output->name.get() : "";
		char const* marker = clip->scrubInDrop ? "*" : "";
		snprintf(line, sizeof(line), "%s%.10s %s %+dst%s", marker, name, isPlaying(*clip) ? "PLAY" : "STOP",
		         static_cast<int>(clipTranspose(*clip)), soundReversed(*clip) ? " REV" : "");
	}
	else {
		snprintf(line, sizeof(line), "No clips");
	}
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	bool const onLength = menuItem == MenuItem::SEQUENCE_LENGTH;
	snprintf(line, sizeof(line), "%sQ %s%s %sSeq %s%s", onLength ? "" : "[",
	         kQuantNames[static_cast<int32_t>(quantize)], onLength ? "" : "]", onLength ? "[" : "",
	         kSeqLengthNames[currentSong->scrubSeqLength], onLength ? "]" : "");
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
	// So that holding LEARN redraws the FX row, which colours what is learned
	mix(currentUIMode == UI_MODE_MIDI_LEARN);
	mix(reinterpret_cast<uintptr_t>(view.learnedThing));
	mix(blinkOn());
	mix(static_cast<uint32_t>(page));
	mix(scroll);
	mix(selectedRow);
	mix(masterNow[0]);
	mix(masterNow[1]);
	mix(fxOn);
	mix(fxChain | (gateOn << 9));
	mix(fxGrid);
	Clip const* recording = scrubRecordingClip();
	mix(recording != nullptr ? recording->loopLength + static_cast<uint32_t>(recording->armState) : 0);
	mix(loopRecording);
	mix(repeatsHeld | (randomAllHeld << 4) | (shuffleHeld << 5) | (static_cast<uint32_t>(repeatNow) << 8));
	mix(static_cast<uint32_t>(autoStage));
	mix(static_cast<uint32_t>(stutterHeld));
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
		mix(clipTranspose(*clip));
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
	mix(currentSong->scrubSeqLength | (slotEdit << 8) | (currentSong->scrubResampleBars << 16));
	mix(reinterpret_cast<uintptr_t>(encoderClip));
	mix(clipForRow(selectedRow) != nullptr && clipForRow(selectedRow)->scrubInDrop);
	mix(menuPage);
	mix(static_cast<uint32_t>(randomItem));
	mix(static_cast<uint32_t>(fxTarget));
	Delay const& songDelay = fxModControllable(nullptr)->delay;
	mix(dlyItem | (static_cast<uint32_t>(songDelay.syncType) << 8)
	    | (static_cast<uint32_t>(songDelay.syncLevel) << 16));
	mix(gateRate | (gatePatternIndex << 8) | (static_cast<uint32_t>(gateItem) << 16));
	mix(rptItem | (lenItem << 8) | (static_cast<uint32_t>(currentSong->scrubSlots[slotEdit].length) << 16));
	for (uint8_t const sync : currentSong->scrubRepeatSync) {
		mix(sync);
	}
	mix(fillItem | (fxEdit << 8) | (fxItem << 16) | (lfoItem << 24) | (rndItem << 26) | (diceItem << 29));
	mix(currentSong->scrubFillOn | (currentSong->scrubFillEvery << 8) | (currentSong->scrubFillFor << 16));
	for (uint8_t const byte : std::bit_cast<std::array<uint8_t, sizeof(ScrubFx)>>(currentSong->scrubFx[fxEdit])) {
		mix(byte);
	}
	if (Clip* clip = clipForRow(selectedRow)) {
		mix(reinterpret_cast<uintptr_t>(clip));
		mix(isPlaying(*clip) | (soundReversed(*clip) << 1) | (clip->scrubRandomOn << 2));
		mix(clip->scrubRandomChance | (clip->scrubRetrigChance << 8) | (clip->scrubPitchChance << 16));
		mix(clip->scrubRandomStep | (clip->scrubRetrigRate << 4) | (clip->scrubPitchRange << 8)
		    | (clip->scrubRetrigRamp << 12) | (clip->scrubPitchInKey << 14) | (clip->scrubLockBars << 15)
		    | (clip->scrubLocked() << 17) | (clip->scrubRevChance << 18));
		mix(clipTranspose(*clip));
	}
	return mix.hash;
}

void ScrubView::graphicsRoutine() {
	masterNow[0] = levelSegment(AudioEngine::approxRMSLevel.l);
	masterNow[1] = levelSegment(AudioEngine::approxRMSLevel.r);
	if (playbackHandler.isEitherClockActive()) {
		recordLastTick = std::max(recordLastTick, nowTick());
		if (recordingSlot >= 0) {
			if (int64_t const fixed = fixedSeqTicks(); fixed > 0 && nowTick() - recordStart >= fixed) {
				finishRecording();
			}
		}
		advanceAutoBuild();
		rampChain();
	}
	else {
		endRecording();
		if (repeatsHeld != 0 || randomAllHeld || autoStage >= 0 || chainOn != 0) {
			releaseDrop();
		}
		Clip* recording = scrubRecordingClip();
		if (recording != nullptr) {
			abortScrubRecording(*recording); // Armed but never got to its launch
		}
	}
	updateTickSquares();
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
					row[i] = slot.playing ? colours::green : colours::green.dim(2);
				}
				else {
					row[i] = colours::grey.dim(2);
				}
			}
			Clip const* recording = scrubRecordingClip();
			bool const armed = recording != nullptr && recording->armState == ArmState::ON_NORMAL;
			bool const master = recording != nullptr && !loopRecording;
			bool const loop = recording != nullptr && loopRecording;
			row[kResampleColumn] = !master ? colours::red.dim(4) : !armed || blinkOn() ? colours::red : colours::black;
			row[kLoopColumn] = !loop                 ? colours::red_orange.dim(4)
			                   : !armed || blinkOn() ? colours::red_orange
			                                         : colours::black;
			row[kNewClipColumn] = colours::grey.dim(1);
			// The random family's colour, not red: red means recording in this row
			row[kShuffleColumn] = shuffleHeld ? colours::pink_full : colours::pink.dim(4);
			row[kCutPageColumn] = page == Page::CUT ? colours::white : colours::grey;
			row[kSpeedPageColumn] = page == Page::SPEED ? colours::white : colours::grey;
		}
		else if (y == kFxRow) {
			for (int32_t x = 0; x < kNumFxMacros; x++) {
				LearnedMIDI const& learned =
				    midiEngine.globalMIDICommands[util::to_underlying(GlobalMIDICommand::SCRUB_FX_1) + x];
				bool const learning = currentUIMode == UI_MODE_MIDI_LEARN;
				if (learning && view.learnedThing == &learned) {
					row[x] = colours::white; // The one a note will land on
				}
				else if (learning && learned.channelOrZone != MIDI_CHANNEL_NONE) {
					row[x] = colours::midi_command;
				}
				else {
					row[x] = (fxOn & (1 << x)) ? kFxColours[x] : kFxColours[x].dim((fxChain & (1 << x)) ? 2 : 4);
				}
			}
			for (int32_t i = 0; i < kNumRepeats; i++) {
				row[kRepeatColumn + i] = repeatNow == i ? colours::cyan_full : colours::darkblue.dim(4 - i);
			}
			row[kAutoColumn] = autoStage >= 0 ? colours::red : colours::red.dim(4);
			// Random all while held, otherwise the chosen clip's random and lock, which shift puts on this pad.
			// Never fully dark, so the pad can be found in the dark.
			Clip const* selected = clipForRow(selectedRow);
			row[kRandomAllColumn] = randomAllHeld             ? colours::pink
			                        : selected == nullptr     ? colours::pink.dim(5)
			                        : selected->scrubLocked() ? colours::cyan_full
			                        : selected->scrubRandomOn ? colours::cyan_full.dim(3)
			                                                  : colours::pink.dim(5);
			for (int32_t i = 0; i < 2; i++) {
				row[kStutterColumn + i] = stutterHeld == kStutterColumn + i ? colours::blue : colours::blue.dim(3);
			}
		}
		else if (r >= 0) {
			Clip* clip = clipForRow(r);
			if (clip == nullptr) {
				if (isNewClipRow(r)) {
					std::fill(row, row + kDisplayWidth, colours::grey.dim(3)); // A slot, as in song view
				}
				continue;
			}
			if (!scrubbable(*clip)) {
				continue;
			}
			RGB const colour = clipColour(clip);
			bool const playing = isPlaying(*clip);

			if (page == Page::CUT) {
				int32_t first = 0;
				int32_t last = kSteps - 1;
				bool const looping = loopSteps(*clip, first, last);
				// Every other pad of the chosen row takes some white, so the row reads as marked whatever
				// colour the clip is. Dimming alone was lost on the dark ones, where the shift rounds to nothing.
				bool const marked =
				    r == selectedRow && runtimeFeatureSettings.isOn(RuntimeFeatureSettingType::ScrubRowMarker);
				uint8_t const dim = looping ? kLoopDim : kLaneDim;
				for (int32_t x = first; x <= last; x++) {
					RGB const lane = colour.dim(dim);
					row[x] = marked && x % 2 == 0 ? RGB::blend(lane, colours::white_full, kMarkerWhite) : lane;
				}
				if (playing) {
					row[currentStep(*clip)] = colour;
				}
			}
			else {
				if (clip->type == ClipType::AUDIO) {
					row[kReverseColumn] = soundReversed(*clip) ? colours::purple : colours::grey;
				}
				int32_t const transpose = clipTranspose(*clip);
				for (int32_t i = 0; i < kNumIntervals; i++) {
					int32_t const interval = kIntervals[i];
					row[kFirstIntervalColumn + i] = interval == transpose ? colour
					                                : interval == 0       ? colour.dim(3)
					                                : interval % 12 == 0  ? colours::grey
					                                                      : colours::grey.dim(1);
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
		image[y][kResyncColumn] = y == kResetAllRow ? colours::white
		                          : y == kLevelRow  ? levelColour(masterNow[0])
		                                            : colours::black;
		image[y][kLaunchColumn] = y == kLevelRow      ? levelColour(masterNow[1])
		                          : y != kResetAllRow ? colours::black
		                          : gateOn            ? colours::yellow
		                                              : colours::yellow.dim((fxChain & (1 << kChainGateBit)) ? 2 : 4);
		int32_t const r = rowForY(y);
		Clip* clip = r >= 0 ? clipForRow(r) : nullptr;
		if (clip == nullptr) {
			continue;
		}
		bool const playing = currentSong->isClipActive(clip);
		bool const offGrid = clip->scrub.loopStart >= 0 || clip->scrub.jumpAtTick >= 0 || clip->scrubRandomOn;
		RGB const resync = r == selectedRow ? colours::white : clip->scrubInDrop ? colours::cyan_full : colours::orange;
		image[y][kResyncColumn] = offGrid ? resync : resync.dim(3);
		if (clip->armState != ArmState::OFF) {
			image[y][kLaunchColumn] = blink ? colours::green : colours::black;
		}
		else {
			image[y][kLaunchColumn] = playing ? colours::green : colours::red_dull;
		}
	}
	return true;
}
