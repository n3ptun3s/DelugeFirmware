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

#include "gui/views/mlre_view.h"
#include "definitions.h"
#include "definitions_cxx.hpp"
#include "gui/colour/palette.h"
#include "gui/l10n/l10n.h"
#include "gui/views/scrub_view.h"
#include "hid/buttons.h"
#include "hid/display/display.h"
#include "hid/display/oled.h"
#include "lib/printf.h" // The firmware's snprintf - newlib's pulls in file I/O stubs that don't exist here
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cstring>

using namespace deluge::mlre;
namespace colours = deluge::gui::colours;

MlreView mlreView{};

namespace {

constexpr int32_t kControlRow = kDisplayHeight - 1;
constexpr int32_t kSelectRow = 0;
constexpr int32_t kPatternColumn = 0;
constexpr int32_t kRecallColumn = 4;
constexpr int32_t kCutPageColumn = 14;
constexpr int32_t kSpeedPageColumn = 15;
constexpr int32_t kReverseColumn = 0;
constexpr int32_t kOctaveColumn = 7; // Column for 1x speed; octaves -3..+3 sit either side of it
constexpr int32_t kRecColumn = kDisplayWidth;
constexpr int32_t kPlayColumn = kDisplayWidth + 1;
constexpr uint8_t kRecBarChoices[] = {1, 2, 4, 8};

constexpr RGB kTrackColours[kNumTracks] = {
    colours::red_orange, colours::yellow, colours::lime, colours::cyan_full, colours::darkblue, colours::magenta_full,
};

// Track 1 sits at the top, just under the control row.
[[nodiscard]] constexpr int32_t trackForRow(int32_t y) {
	return (y >= 1 && y <= kNumTracks) ? kNumTracks - y : -1;
}

[[nodiscard]] bool blinkOn() {
	return (AudioEngine::audioSampleTimer / (kSampleRate / 4)) & 1;
}

[[nodiscard]] const char* stateName(const Track& track) {
	switch (track.state) {
	case TrackState::EMPTY:
		return "EMPTY";
	case TrackState::ARMED:
		return "ARMED";
	case TrackState::RECORDING_FRESH:
		return "REC";
	default:
		if (track.overdub) {
			return "DUB";
		}
		return track.playing ? "PLAY" : "STOP";
	}
}

} // namespace

bool MlreView::opened() {
	focusRegained();
	return true;
}

void MlreView::focusRegained() {
	std::fill(std::begin(heldStep), std::end(heldStep), -1);
	lastPadSignature = 0;
	lastDisplaySignature = 0;
	uiNeedsRendering(this);
	refreshDisplay();
}

// --- Input -----------------------------------------------------------------------------------------------------

ActionResult MlreView::padAction(int32_t x, int32_t y, int32_t velocity) {
	bool const on = velocity != 0;
	bool const shift = Buttons::isShiftButtonPressed();
	int32_t const track = trackForRow(y);

	if (x >= kDisplayWidth) {
		if (track < 0 || !on) {
			return ActionResult::DEALT_WITH;
		}
		selectTrack(track);
		if (x == kRecColumn) {
			if (shift) {
				engine.clearTrack(track);
				display->displayPopup("CLEAR");
			}
			else if (!engine.recordPress(track)) {
				display->displayPopup(deluge::l10n::get(deluge::l10n::String::STRING_FOR_ERROR_INSUFFICIENT_RAM));
			}
		}
		else if (x == kPlayColumn && engine.tracks[track].hasAudio()) {
			engine.setPlaying(track, !engine.tracks[track].playing);
		}
	}
	else if (track >= 0) {
		trackRowPress(track, x, on);
	}
	else if (!on) {
		return ActionResult::DEALT_WITH;
	}
	else if (y == kControlRow) {
		if (x >= kPatternColumn && x < kPatternColumn + kNumPatterns) {
			engine.patternPress(x - kPatternColumn, shift);
		}
		else if (x >= kRecallColumn && x < kRecallColumn + kNumRecalls) {
			engine.recallPress(x - kRecallColumn, shift);
		}
		else if (x == kCutPageColumn) {
			page = Page::CUT;
		}
		else if (x == kSpeedPageColumn) {
			page = Page::SPEED;
		}
	}
	else if (y == kSelectRow && x < kNumTracks) {
		selectTrack(x);
	}

	uiNeedsRendering(this);
	refreshDisplay();
	return ActionResult::DEALT_WITH;
}

void MlreView::trackRowPress(int32_t track, int32_t x, bool on) {
	Track const& state = engine.tracks[track];

	if (!on) {
		if (heldStep[track] == x) {
			heldStep[track] = -1;
		}
		return;
	}

	selectTrack(track);

	if (page == Page::CUT) {
		if (heldStep[track] >= 0 && heldStep[track] != x) {
			engine.loop(track, heldStep[track], x);
		}
		else {
			heldStep[track] = static_cast<int8_t>(x);
			engine.cut(track, x);
		}
		return;
	}

	if (x == kReverseColumn) {
		engine.setReversed(track, !state.reversed);
	}
	else if (x >= kOctaveColumn + kMinOctave && x <= kOctaveColumn + kMaxOctave) {
		engine.setOctave(track, x - kOctaveColumn);
	}
}

ActionResult MlreView::buttonAction(deluge::hid::Button b, bool on, bool inCardRoutine) {
	using namespace deluge::hid::button;

	if (b == KEYBOARD && Buttons::isShiftButtonPressed()) {
		if (on) {
			changeUISideways(&scrubView);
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
		if (on) {
			param = static_cast<Param>((static_cast<int32_t>(param) + 1) % static_cast<int32_t>(Param::NUM));
			refreshDisplay();
		}
		return ActionResult::DEALT_WITH;
	}
	// Play, record, tempo, shift etc. keep their global behaviour.
	return ActionResult::NOT_DEALT_WITH;
}

void MlreView::selectEncoderAction(int8_t offset) {
	editParam(param, offset);
}

ActionResult MlreView::horizontalEncoderAction(int32_t offset) {
	editParam(Param::LENGTH, offset);
	return ActionResult::DEALT_WITH;
}

ActionResult MlreView::verticalEncoderAction(int32_t offset, bool inCardRoutine) {
	selectTrack(std::clamp<int32_t>(selectedTrack - offset, 0, kNumTracks - 1));
	uiNeedsRendering(this);
	refreshDisplay();
	return ActionResult::DEALT_WITH;
}

void MlreView::modEncoderAction(int32_t whichModEncoder, int32_t offset) {
	editParam(whichModEncoder == 0 ? Param::LEVEL : Param::CUTOFF, offset);
}

void MlreView::editParam(Param edited, int32_t offset) {
	Track& track = engine.tracks[selectedTrack];
	param = edited;
	switch (edited) {
	case Param::FEEDBACK:
		track.feedback = std::clamp(track.feedback + offset * 0.01f, 0.f, 1.f);
		break;
	case Param::LENGTH: {
		auto const* current = std::find(std::begin(kRecBarChoices), std::end(kRecBarChoices), track.recBars);
		auto index = static_cast<int32_t>(current - std::begin(kRecBarChoices)) + offset;
		index = std::clamp<int32_t>(index, 0, std::size(kRecBarChoices) - 1);
		track.recBars = kRecBarChoices[index];
		break;
	}
	case Param::LEVEL:
		track.level = std::clamp(track.level + offset * 0.02f, 0.f, 1.f);
		break;
	case Param::PAN:
		track.pan = std::clamp(track.pan + offset * 0.05f, -1.f, 1.f);
		break;
	case Param::CUTOFF:
		engine.setCutoff(selectedTrack, track.cutoff + offset * 0.02f);
		break;
	case Param::INPUT: {
		int32_t const n = static_cast<int32_t>(InputSource::NUM);
		engine.inputSource = static_cast<InputSource>((static_cast<int32_t>(engine.inputSource) + offset % n + n) % n);
		break;
	}
	case Param::QUANTIZE: {
		int32_t const n = static_cast<int32_t>(Quantize::NUM);
		engine.quantize = static_cast<Quantize>((static_cast<int32_t>(engine.quantize) + offset % n + n) % n);
		break;
	}
	default:
		break;
	}
	refreshDisplay();
}

void MlreView::selectTrack(int32_t track) {
	selectedTrack = track;
}

// --- Display ---------------------------------------------------------------------------------------------------

void MlreView::formatParam(char* buffer, size_t size, bool shortForm) const {
	Track const& track = engine.tracks[selectedTrack];
	static constexpr const char* kInputNames[] = {"IN L+R", "IN L", "IN R", "RESAMPLE"};
	static constexpr const char* kInputShort[] = {"IN S", "IN L", "IN R", "RSMP"};
	static constexpr const char* kQuantNames[] = {"OFF", "1/16", "1/8", "1/4", "BAR"};
	static constexpr const char* kQuantShort[] = {"QOFF", "Q16", "Q8", "Q4", "QBAR"};
	auto const percent = [](float value) { return static_cast<int32_t>(value * 100.f + 0.5f); };

	switch (param) {
	case Param::FEEDBACK:
		snprintf(buffer, size, shortForm ? "FB%d" : "Feedback %d%%", percent(track.feedback));
		break;
	case Param::LENGTH:
		snprintf(buffer, size, shortForm ? "LEN%d" : "Rec length %d bar", track.recBars);
		break;
	case Param::LEVEL:
		snprintf(buffer, size, shortForm ? "LV%d" : "Level %d%%", percent(track.level));
		break;
	case Param::PAN:
		snprintf(buffer, size, shortForm ? "P%d" : "Pan %d", static_cast<int32_t>(track.pan * 50.f));
		break;
	case Param::CUTOFF:
		snprintf(buffer, size, shortForm ? "LP%d" : "Lowpass %d%%", percent(track.cutoff));
		break;
	case Param::INPUT:
		snprintf(buffer, size, "%s", (shortForm ? kInputShort : kInputNames)[static_cast<int32_t>(engine.inputSource)]);
		break;
	case Param::QUANTIZE:
		snprintf(buffer, size, shortForm ? "%s" : "Quantize %s",
		         (shortForm ? kQuantShort : kQuantNames)[static_cast<int32_t>(engine.quantize)]);
		break;
	default:
		buffer[0] = 0;
		break;
	}
}

void MlreView::refreshDisplay() {
	if (getCurrentUI() != this) {
		return;
	}
	if (display->haveOLED()) {
		renderUIsForOled();
		return;
	}
	char buffer[8];
	formatParam(buffer, sizeof(buffer), true);
	display->setText(buffer);
}

void MlreView::renderOLED(deluge::hid::display::oled_canvas::Canvas& canvas) {
	Track const& track = engine.tracks[selectedTrack];
	char line[32];
	int32_t y = OLED_MAIN_TOPMOST_PIXEL + 2;

	snprintf(line, sizeof(line), "MLRE  T%d  %s", static_cast<int>(selectedTrack + 1),
	         page == Page::CUT ? "CUT" : "SPEED");
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	if (track.hasAudio()) {
		snprintf(line, sizeof(line), "%s  %.1fs  oct%+d%s", stateName(track),
		         static_cast<double>(track.length) / kSampleRate, track.octave, track.reversed ? " REV" : "");
	}
	else {
		snprintf(line, sizeof(line), "%s", stateName(track));
	}
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
	y += kTextSpacingY + 3;

	formatParam(line, sizeof(line), false);
	canvas.drawString(line, 0, y, kTextSpacingX, kTextSpacingY);
}

// --- Pads ------------------------------------------------------------------------------------------------------

namespace {
struct Hasher {
	uint32_t hash = 2166136261u;
	void operator()(uint32_t value) { hash = (hash ^ value) * 16777619u; }
};
} // namespace

uint32_t MlreView::padSignature() const {
	Hasher mix;
	mix(blinkOn());
	mix(static_cast<uint32_t>(page));
	mix(selectedTrack);
	for (Track const& track : engine.tracks) {
		mix(track.currentStep());
		mix(static_cast<uint32_t>(track.state));
		mix(track.playing | (track.overdub << 1) | (track.reversed << 2) | ((track.gain > 0.f) << 3));
		mix(track.octave);
		mix(track.loopFirst | (track.loopLast << 8));
		if (track.state == TrackState::RECORDING_FRESH && track.recTarget > 0) {
			mix(track.recPos * kNumSteps / track.recTarget);
		}
	}
	for (Pattern const& pattern : engine.patterns) {
		mix(static_cast<uint32_t>(pattern.state));
	}
	for (Recall const& recall : engine.recalls) {
		mix(recall.used);
	}
	return mix.hash;
}

// Only what the OLED shows, so moving playheads don't trigger a redraw every step.
uint32_t MlreView::displaySignature() const {
	Track const& track = engine.tracks[selectedTrack];
	Hasher mix;
	mix(static_cast<uint32_t>(page));
	mix(selectedTrack);
	mix(static_cast<uint32_t>(track.state));
	mix(track.playing | (track.overdub << 1) | (track.reversed << 2));
	mix(track.octave);
	mix(track.length);
	return mix.hash;
}

void MlreView::graphicsRoutine() {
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

bool MlreView::renderMainPads(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
                              uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth], bool drawUndefinedArea) {
	if (image == nullptr) {
		return true;
	}

	bool const blink = blinkOn();

	for (int32_t y = 0; y < kDisplayHeight; y++) {
		if (!(whichRows & (1 << y))) {
			continue;
		}
		RGB* row = image[y];
		std::fill(row, row + kDisplayWidth, colours::black);
		int32_t const t = trackForRow(y);

		if (y == kControlRow) {
			for (int32_t p = 0; p < kNumPatterns; p++) {
				RGB colour = colours::grey;
				switch (engine.patterns[p].state) {
				case Pattern::State::ARMED:
					colour = blink ? colours::orange : colours::black;
					break;
				case Pattern::State::RECORDING:
					colour = colours::red;
					break;
				case Pattern::State::PLAYING:
					colour = colours::green;
					break;
				case Pattern::State::STOPPED:
					colour = colours::green.dim(3);
					break;
				default:
					break;
				}
				row[kPatternColumn + p] = colour;
			}
			for (int32_t r = 0; r < kNumRecalls; r++) {
				row[kRecallColumn + r] = engine.recalls[r].used ? colours::blue : colours::grey;
			}
			row[kCutPageColumn] = page == Page::CUT ? colours::white : colours::grey;
			row[kSpeedPageColumn] = page == Page::SPEED ? colours::white : colours::grey;
		}
		else if (y == kSelectRow) {
			for (int32_t i = 0; i < kNumTracks; i++) {
				row[i] = (i == selectedTrack) ? kTrackColours[i] : kTrackColours[i].dim(4);
			}
		}
		else if (t >= 0) {
			Track const& track = engine.tracks[t];
			RGB const colour = kTrackColours[t];

			if (track.state == TrackState::ARMED) {
				std::fill(row, row + kDisplayWidth, blink ? colours::red.dim(4) : colours::black);
			}
			else if (track.state == TrackState::RECORDING_FRESH) {
				int32_t const lit = track.recTarget > 0 ? (track.recPos * kNumSteps / track.recTarget) + 1 : kNumSteps;
				std::fill(row, row + std::min(lit, kNumSteps), colours::red);
			}
			else if (track.hasAudio() && page == Page::CUT) {
				for (int32_t x = track.loopFirst; x <= track.loopLast; x++) {
					row[x] = colour.dim(4);
				}
				int32_t const step = track.currentStep();
				if (step >= 0 && (track.playing || track.gain > 0.f)) {
					row[step] = colour;
				}
			}
			else if (track.hasAudio()) {
				row[kReverseColumn] = track.reversed ? colours::purple : colours::grey;
				for (int32_t o = kMinOctave; o <= kMaxOctave; o++) {
					row[kOctaveColumn + o] = (o == track.octave) ? colour : (o == 0 ? colour.dim(4) : colours::grey);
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

bool MlreView::renderSidebar(uint32_t whichRows, RGB image[][kDisplayWidth + kSideBarWidth],
                             uint8_t occupancyMask[][kDisplayWidth + kSideBarWidth]) {
	if (image == nullptr) {
		return true;
	}

	bool const blink = blinkOn();

	for (int32_t y = 0; y < kDisplayHeight; y++) {
		if (!(whichRows & (1 << y))) {
			continue;
		}
		image[y][kRecColumn] = colours::black;
		image[y][kPlayColumn] = colours::black;
		int32_t const t = trackForRow(y);
		if (t < 0) {
			continue;
		}
		Track const& track = engine.tracks[t];
		switch (track.state) {
		case TrackState::EMPTY:
			image[y][kRecColumn] = colours::red_dull;
			break;
		case TrackState::ARMED:
			image[y][kRecColumn] = blink ? colours::red : colours::black;
			break;
		case TrackState::RECORDING_FRESH:
			image[y][kRecColumn] = colours::red;
			break;
		case TrackState::LOOPING:
			image[y][kRecColumn] = track.overdub ? colours::red : colours::red_dull;
			image[y][kPlayColumn] = track.playing ? colours::green : colours::green.dim(4);
			break;
		}
	}
	return true;
}
