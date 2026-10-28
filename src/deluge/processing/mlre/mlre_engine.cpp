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

#include "processing/mlre/mlre_engine.h"
#include "definitions.h"
#include "memory/general_memory_allocator.h"
#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <cmath>

extern "C" {
#include "drivers/ssi/ssi.h"
}

namespace deluge::mlre {

PLACE_SDRAM_BSS MlreEngine engine;

namespace {

// Events are applied at this granularity inside a render window, so quantised and pattern events land within a
// third of a millisecond of their target time.
constexpr int32_t kEventChunk = 16;

// Stored samples use 16-bit range. Playing back at <<13 matches the level the Deluge monitors its input at
// (input >> 3), so a recorded loop comes back as loud as it went in.
constexpr float kOutputScale = 8192.f;
constexpr float kInputScale = 1.f / 65536.f;
constexpr float kResampleScale = 1.f / 8192.f;

[[gnu::always_inline]] inline int16_t saturate16(float value) {
	return static_cast<int16_t>(std::clamp(value, -32768.f, 32767.f));
}

[[gnu::always_inline]] inline float readInterpolated(const int16_t* buffer, uint32_t length, double pos) {
	double const len = length;
	while (pos >= len) {
		pos -= len;
	}
	while (pos < 0) {
		pos += len;
	}
	auto i0 = static_cast<uint32_t>(pos);
	if (i0 >= length) {
		i0 = 0;
	}
	uint32_t const i1 = (i0 + 1 >= length) ? 0 : i0 + 1;
	auto const frac = static_cast<float>(pos - i0);
	return buffer[i0] + (buffer[i1] - buffer[i0]) * frac;
}

[[nodiscard]] double stepToPos(const Track& track, int32_t step) {
	return static_cast<double>(track.length) * step / kNumSteps;
}

[[nodiscard]] bool clockRunning() {
	return playbackHandler.isEitherClockActive() && currentSong != nullptr;
}

} // namespace

int32_t Track::currentStep() const {
	if (!hasAudio()) {
		return -1;
	}
	auto step = static_cast<int32_t>(pos * kNumSteps / length);
	return std::clamp<int32_t>(step, 0, kNumSteps - 1);
}

// --- Clock -----------------------------------------------------------------------------------------------------

uint32_t MlreEngine::gridLengthSamples(Quantize grid) const {
	if (!clockRunning()) {
		return 0;
	}
	uint32_t ticks = 0;
	switch (grid) {
	case Quantize::SIXTEENTH:
		ticks = currentSong->getSixteenthNoteLength();
		break;
	case Quantize::EIGHTH:
		ticks = currentSong->getSixteenthNoteLength() * 2;
		break;
	case Quantize::QUARTER:
		ticks = currentSong->getQuarterNoteLength();
		break;
	case Quantize::BAR:
		ticks = currentSong->getBarLength();
		break;
	default:
		return 0;
	}
	return static_cast<uint32_t>(ticks * playbackHandler.getTimePerInternalTickFloat());
}

uint32_t MlreEngine::nextGridTime(Quantize grid, bool allowLate) const {
	uint32_t const now = AudioEngine::audioSampleTimer;
	if (grid == Quantize::OFF || !clockRunning()) {
		return now;
	}
	uint32_t gridTicks = 0;
	switch (grid) {
	case Quantize::SIXTEENTH:
		gridTicks = currentSong->getSixteenthNoteLength();
		break;
	case Quantize::EIGHTH:
		gridTicks = currentSong->getSixteenthNoteLength() * 2;
		break;
	case Quantize::QUARTER:
		gridTicks = currentSong->getQuarterNoteLength();
		break;
	default:
		gridTicks = currentSong->getBarLength();
		break;
	}
	if (gridTicks == 0) {
		return now;
	}
	uint32_t remainder = 0;
	int64_t const tick = playbackHandler.getCurrentInternalTickCount(&remainder);
	if (tick < 0) {
		return now;
	}
	float const timePerTick = playbackHandler.getTimePerInternalTickFloat();
	auto const ticksIntoGrid = static_cast<uint32_t>(tick % gridTicks);
	float const samplesIntoGrid = ticksIntoGrid * timePerTick + remainder;
	float const gridSamples = gridTicks * timePerTick;

	// A press that lands just after a grid line was meant for that line, not the next one.
	if (allowLate && samplesIntoGrid < gridSamples * 0.125f) {
		return now - static_cast<uint32_t>(samplesIntoGrid);
	}
	return now + static_cast<uint32_t>(gridSamples - samplesIntoGrid);
}

// --- Events ----------------------------------------------------------------------------------------------------

void MlreEngine::userEvent(Event event) {
	event.time = nextGridTime(quantize, true);
	recordIntoPatterns(event);
	uint32_t const now = AudioEngine::audioSampleTimer;
	if (static_cast<int32_t>(event.time - now) <= 0) {
		apply(event, now - event.time);
	}
	else {
		schedule(event);
	}
}

void MlreEngine::schedule(Event event) {
	if (queueCount >= kQueueSize) {
		apply(event);
		return;
	}
	queue[queueCount++] = event;
}

void MlreEngine::recordIntoPatterns(const Event& event) {
	for (Pattern& pattern : patterns) {
		if (pattern.state == Pattern::State::ARMED) {
			pattern.state = Pattern::State::RECORDING;
			pattern.startTime = event.time;
			pattern.numEvents = 0;
		}
		if (pattern.state == Pattern::State::RECORDING && pattern.numEvents < kMaxPatternEvents) {
			Event& stored = pattern.events[pattern.numEvents++];
			stored = event;
			stored.time = event.time - pattern.startTime;
		}
	}
}

void MlreEngine::processDueEvents(uint32_t now) {
	for (int32_t i = 0; i < queueCount;) {
		if (static_cast<int32_t>(queue[i].time - now) <= 0) {
			Event const event = queue[i];
			std::copy(&queue[i + 1], &queue[queueCount], &queue[i]);
			queueCount--;
			apply(event, now - event.time);
		}
		else {
			i++;
		}
	}

	for (Pattern& pattern : patterns) {
		if (pattern.state != Pattern::State::PLAYING || pattern.length == 0) {
			continue;
		}
		while (true) {
			auto const elapsed = static_cast<int32_t>(now - pattern.startTime);
			if (elapsed < 0) {
				break;
			}
			while (pattern.playIndex < pattern.numEvents
			       && pattern.events[pattern.playIndex].time <= static_cast<uint32_t>(elapsed)) {
				Event const& event = pattern.events[pattern.playIndex++];
				apply(event, elapsed - event.time);
			}
			if (static_cast<uint32_t>(elapsed) < pattern.length) {
				break;
			}
			pattern.startTime += pattern.length;
			pattern.playIndex = 0;
		}
	}
}

void MlreEngine::jump(Track& track, double newPos, uint32_t lateBy) {
	track.fadePos = track.pos;
	track.fadeRemaining = kFadeSamples;
	track.lastWriteIndex = -1;
	if (lateBy > 0 && track.length > 0) {
		// Land where the head would be had the jump happened on the grid line.
		double const loopStart = static_cast<double>(track.length) * track.loopFirst / kNumSteps;
		double const loopLength = static_cast<double>(track.length) * (track.loopLast + 1) / kNumSteps - loopStart;
		double const rate = std::ldexp(1.0, track.octave) * (track.reversed ? -1.0 : 1.0);
		double offset = std::fmod(newPos - loopStart + lateBy * rate, loopLength);
		if (offset < 0) {
			offset += loopLength;
		}
		newPos = loopStart + offset;
	}
	track.pos = newPos;
}

void MlreEngine::apply(const Event& event, uint32_t lateBy) {
	if (event.track >= kNumTracks) {
		return;
	}
	Track& track = tracks[event.track];

	switch (event.type) {
	case EventType::REC_BEGIN:
		if (track.state == TrackState::ARMED) {
			track.state = TrackState::RECORDING_FRESH;
			track.recPos = 0;
		}
		return;
	case EventType::REC_END:
		if (track.state == TrackState::RECORDING_FRESH) {
			finishFreshRecording(track);
		}
		return;
	default:
		break;
	}

	if (!track.hasAudio()) {
		return;
	}

	switch (event.type) {
	case EventType::CUT:
		track.loopFirst = 0;
		track.loopLast = kNumSteps - 1;
		jump(track, stepToPos(track, event.a), lateBy);
		track.playing = true;
		break;
	case EventType::LOOP:
		track.loopFirst = std::min(event.a, event.b);
		track.loopLast = std::max(event.a, event.b);
		jump(track, track.reversed ? stepToPos(track, track.loopLast + 1) - 1.0 : stepToPos(track, track.loopFirst),
		     lateBy);
		track.playing = true;
		break;
	case EventType::OCTAVE:
		track.octave = std::clamp<int32_t>(static_cast<int32_t>(event.a) + kMinOctave, kMinOctave, kMaxOctave);
		break;
	case EventType::REVERSE:
		track.reversed = event.a != 0;
		break;
	case EventType::PLAY:
		if (!track.playing) {
			track.playing = true;
			jump(track,
			     track.reversed ? stepToPos(track, track.loopLast + 1) - 1.0 : stepToPos(track, track.loopFirst));
			// Nothing was sounding, so there's nothing to crossfade from - the gain ramp fades in instead.
			track.fadeRemaining = 0;
		}
		break;
	case EventType::STOP:
		track.playing = false;
		track.overdub = false;
		break;
	default:
		break;
	}
}

// --- UI entry points -------------------------------------------------------------------------------------------

void MlreEngine::cut(int32_t track, int32_t step) {
	userEvent({.type = EventType::CUT, .track = static_cast<uint8_t>(track), .a = static_cast<uint8_t>(step)});
}

void MlreEngine::loop(int32_t track, int32_t first, int32_t last) {
	userEvent({.type = EventType::LOOP,
	           .track = static_cast<uint8_t>(track),
	           .a = static_cast<uint8_t>(first),
	           .b = static_cast<uint8_t>(last)});
}

void MlreEngine::setOctave(int32_t track, int32_t octave) {
	userEvent({.type = EventType::OCTAVE,
	           .track = static_cast<uint8_t>(track),
	           .a = static_cast<uint8_t>(std::clamp(octave, kMinOctave, kMaxOctave) - kMinOctave)});
}

void MlreEngine::setReversed(int32_t track, bool reversed) {
	userEvent({.type = EventType::REVERSE, .track = static_cast<uint8_t>(track), .a = reversed});
}

void MlreEngine::setPlaying(int32_t track, bool playing) {
	userEvent({.type = playing ? EventType::PLAY : EventType::STOP, .track = static_cast<uint8_t>(track)});
}

bool MlreEngine::recordPress(int32_t t) {
	Track& track = tracks[t];
	switch (track.state) {
	case TrackState::EMPTY: {
		if (track.buffer == nullptr) {
			// Not allocExternal(): that region is only 2 MiB. allocLowSpeed() falls back to the big stealable region,
			// pushing out sample cache but never being stolen itself.
			track.buffer = static_cast<int16_t*>(
			    GeneralMemoryAllocator::get().allocLowSpeed(kTrackBufferSamples * sizeof(int16_t)));
			if (track.buffer == nullptr) {
				return false;
			}
		}
		track.state = TrackState::ARMED;
		uint32_t const barSamples = gridLengthSamples(Quantize::BAR);
		track.recTarget = std::min<uint32_t>(barSamples * track.recBars, kTrackBufferSamples);
		Event begin{.type = EventType::REC_BEGIN, .track = static_cast<uint8_t>(t)};
		begin.time = nextGridTime(quantize == Quantize::OFF ? Quantize::OFF : Quantize::BAR, false);
		if (begin.time == AudioEngine::audioSampleTimer) {
			apply(begin);
		}
		else {
			schedule(begin);
		}
		break;
	}
	case TrackState::ARMED:
		// Cancelled before it began - the queued REC_BEGIN finds the track no longer armed and does nothing.
		track.state = TrackState::EMPTY;
		break;
	case TrackState::RECORDING_FRESH: {
		Event end{.type = EventType::REC_END, .track = static_cast<uint8_t>(t)};
		end.time = nextGridTime(quantize == Quantize::OFF ? Quantize::OFF : Quantize::BAR, false);
		if (end.time == AudioEngine::audioSampleTimer) {
			apply(end);
		}
		else {
			schedule(end);
		}
		break;
	}
	case TrackState::LOOPING:
		track.overdub = !track.overdub;
		track.lastWriteIndex = -1;
		if (track.overdub && !track.playing) {
			setPlaying(t, true);
		}
		break;
	}
	return true;
}

void MlreEngine::finishFreshRecording(Track& track) {
	if (track.recPos < kFadeSamples) {
		track.state = TrackState::EMPTY;
		return;
	}
	track.length = track.recPos;
	track.state = TrackState::LOOPING;
	track.loopFirst = 0;
	track.loopLast = kNumSteps - 1;
	// Recording just reached the loop end, so carrying on from the start is seamless.
	track.pos = track.reversed ? track.length - 1.0 : 0;
	track.fadeRemaining = 0;
	track.lastWriteIndex = -1;
	track.playing = true;
	track.gain = 1.f;
	track.overdub = false;
}

void MlreEngine::clearTrack(int32_t t) {
	Track& track = tracks[t];
	if (track.buffer != nullptr) {
		GeneralMemoryAllocator::get().dealloc(track.buffer);
	}
	uint8_t const recBars = track.recBars;
	float const level = track.level;
	float const pan = track.pan;
	float const feedback = track.feedback;
	track = Track{};
	track.recBars = recBars;
	track.level = level;
	track.pan = pan;
	track.feedback = feedback;
}

void MlreEngine::setCutoff(int32_t t, float cutoff) {
	Track& track = tracks[t];
	track.cutoff = std::clamp(cutoff, 0.f, 1.f);
	// 20 Hz .. 20 kHz, exponential, clamped well below Nyquist.
	float const hz = std::min(20.f * std::pow(1000.f, track.cutoff), kSampleRate * 0.45f);
	float const g = std::tan(static_cast<float>(M_PI) * hz / kSampleRate);
	constexpr float k = 1.0f; // Damping, moderate resonance
	track.a1 = 1.f / (1.f + g * (g + k));
	track.a2 = g * track.a1;
	track.a3 = g * track.a2;
}

void MlreEngine::patternPress(int32_t p, bool clear) {
	Pattern& pattern = patterns[p];
	if (clear) {
		pattern.state = Pattern::State::EMPTY;
		pattern.numEvents = 0;
		return;
	}
	switch (pattern.state) {
	case Pattern::State::EMPTY:
		pattern.state = Pattern::State::ARMED;
		break;
	case Pattern::State::ARMED:
		pattern.state = Pattern::State::EMPTY;
		break;
	case Pattern::State::RECORDING: {
		if (pattern.numEvents == 0) {
			pattern.state = Pattern::State::EMPTY;
			break;
		}
		uint32_t length = AudioEngine::audioSampleTimer - pattern.startTime;
		uint32_t const grid = gridLengthSamples(quantize);
		if (grid > 0) {
			length = std::max<uint32_t>(1, (length + grid / 2) / grid) * grid;
		}
		pattern.length = std::max<uint32_t>(length, 1);
		pattern.startTime += pattern.length;
		pattern.playIndex = 0;
		pattern.state = Pattern::State::PLAYING;
		break;
	}
	case Pattern::State::PLAYING:
		pattern.state = Pattern::State::STOPPED;
		break;
	case Pattern::State::STOPPED:
		pattern.startTime = nextGridTime(quantize, true);
		pattern.playIndex = 0;
		pattern.state = Pattern::State::PLAYING;
		break;
	}
}

void MlreEngine::recallPress(int32_t r, bool clear) {
	Recall& recall = recalls[r];
	if (clear) {
		recall.used = false;
		return;
	}
	if (!recall.used) {
		for (int32_t t = 0; t < kNumTracks; t++) {
			Track const& track = tracks[t];
			recall.tracks[t] = {
			    .playing = track.playing,
			    .reversed = track.reversed,
			    .octave = track.octave,
			    .loopFirst = track.loopFirst,
			    .loopLast = track.loopLast,
			    .step = static_cast<uint8_t>(std::max<int32_t>(track.currentStep(), 0)),
			};
		}
		recall.used = true;
		return;
	}
	for (int32_t t = 0; t < kNumTracks; t++) {
		Track& track = tracks[t];
		if (!track.hasAudio()) {
			continue;
		}
		TrackSnapshot const& snapshot = recall.tracks[t];
		track.reversed = snapshot.reversed;
		track.octave = snapshot.octave;
		track.loopFirst = snapshot.loopFirst;
		track.loopLast = snapshot.loopLast;
		track.playing = snapshot.playing;
		int32_t const step = std::clamp<int32_t>(snapshot.step, snapshot.loopFirst, snapshot.loopLast);
		jump(track, stepToPos(track, step));
	}
}

bool MlreEngine::anyBufferAllocated() const {
	return std::ranges::any_of(tracks, [](const Track& track) { return track.buffer != nullptr; });
}

void MlreEngine::freeAll() {
	for (int32_t t = 0; t < kNumTracks; t++) {
		clearTrack(t);
	}
	for (Pattern& pattern : patterns) {
		pattern.state = Pattern::State::EMPTY;
		pattern.numEvents = 0;
	}
	for (Recall& recall : recalls) {
		recall.used = false;
	}
	queueCount = 0;
}

// --- Audio -----------------------------------------------------------------------------------------------------

void MlreEngine::renderTrack(Track& track, const float* input, int32_t numSamples, StereoSample* out) {
	if (track.state == TrackState::RECORDING_FRESH) {
		for (int32_t i = 0; i < numSamples; i++) {
			if ((track.recTarget != 0 && track.recPos >= track.recTarget) || track.recPos >= kTrackBufferSamples) {
				finishFreshRecording(track);
				return;
			}
			track.buffer[track.recPos++] = saturate16(input[i]);
		}
		return;
	}

	if (!track.hasAudio() || (!track.playing && track.gain <= 0.f)) {
		return;
	}

	double const rate = std::ldexp(1.0, track.octave) * (track.reversed ? -1.0 : 1.0);
	double const length = track.length;
	double const loopStart = length * track.loopFirst / kNumSteps;
	double const loopEnd = length * (track.loopLast + 1) / kNumSteps;
	double const loopLength = loopEnd - loopStart;
	float const targetGain = track.playing ? 1.f : 0.f;
	constexpr float kGainStep = 1.f / kFadeSamples;
	float const gainL = track.level * std::min(1.f, 1.f - track.pan) * kOutputScale;
	float const gainR = track.level * std::min(1.f, 1.f + track.pan) * kOutputScale;
	bool const filtered = track.cutoff < 1.f;

	for (int32_t i = 0; i < numSamples; i++) {
		float sample = readInterpolated(track.buffer, track.length, track.pos);
		if (track.fadeRemaining > 0) {
			float const fade = static_cast<float>(track.fadeRemaining) / kFadeSamples;
			sample = sample * (1.f - fade) + readInterpolated(track.buffer, track.length, track.fadePos) * fade;
			track.fadePos += rate;
			track.fadeRemaining--;
		}

		if (track.overdub) {
			auto const index = static_cast<int32_t>(track.pos);
			// At other speeds than 1x, write once per buffer cell - never feed the same cell back into itself twice.
			if (index != track.lastWriteIndex && index >= 0 && static_cast<uint32_t>(index) < track.length) {
				track.buffer[index] = saturate16(track.buffer[index] * track.feedback + input[i]);
				track.lastWriteIndex = index;
			}
		}

		track.pos += rate;
		bool const pastEnd = rate > 0 ? track.pos >= loopEnd : track.pos < loopStart;
		if (pastEnd) {
			double wrapped = rate > 0 ? track.pos - loopLength : track.pos + loopLength;
			if (wrapped < loopStart || wrapped >= loopEnd) {
				wrapped = rate > 0 ? loopStart : loopEnd - 1.0;
			}
			jump(track, wrapped);
		}

		if (track.gain < targetGain) {
			track.gain = std::min(targetGain, track.gain + kGainStep);
		}
		else if (track.gain > targetGain) {
			track.gain = std::max(targetGain, track.gain - kGainStep);
		}

		if (filtered) {
			float const v3 = sample - track.ic2;
			float const v1 = track.a1 * track.ic1 + track.a2 * v3;
			float const v2 = track.ic2 + track.a2 * track.ic1 + track.a3 * v3;
			track.ic1 = 2.f * v1 - track.ic1;
			track.ic2 = 2.f * v2 - track.ic2;
			sample = v2;
		}

		sample *= track.gain;
		out[i].l += static_cast<int32_t>(sample * gainL);
		out[i].r += static_cast<int32_t>(sample * gainR);
	}

	if (!track.playing && track.gain <= 0.f) {
		track.fadeRemaining = 0;
	}
}

void MlreEngine::render(std::span<StereoSample> buffer) {
	bool active = queueCount > 0;
	bool needInput = false;
	for (const Track& track : tracks) {
		active |= track.state != TrackState::EMPTY;
		needInput |= track.state == TrackState::RECORDING_FRESH || track.overdub;
	}
	for (const Pattern& pattern : patterns) {
		active |= pattern.state == Pattern::State::PLAYING;
	}
	if (!active) {
		return;
	}

	auto const numSamples = static_cast<int32_t>(buffer.size());
	float input[SSI_TX_BUFFER_NUM_SAMPLES];
	if (needInput) {
		auto const* inputPos = reinterpret_cast<const int32_t*>(AudioEngine::i2sRXBufferPos);
		for (int32_t i = 0; i < numSamples; i++) {
			switch (inputSource) {
			case InputSource::IN_LEFT:
				input[i] = inputPos[0] * kInputScale;
				break;
			case InputSource::IN_RIGHT:
				input[i] = inputPos[1] * kInputScale;
				break;
			case InputSource::RESAMPLE:
				// Taken before any track is mixed in below, so the song's output without mlre itself.
				input[i] = ((buffer[i].l >> 1) + (buffer[i].r >> 1)) * kResampleScale;
				break;
			default:
				input[i] = ((inputPos[0] >> 1) + (inputPos[1] >> 1)) * kInputScale;
				break;
			}
			inputPos += NUM_MONO_INPUT_CHANNELS;
			if (inputPos >= getRxBufferEnd()) {
				inputPos -= SSI_RX_BUFFER_NUM_SAMPLES * NUM_MONO_INPUT_CHANNELS;
			}
		}
	}
	else {
		std::fill_n(input, numSamples, 0.f);
	}

	uint32_t const now = AudioEngine::audioSampleTimer;
	for (int32_t offset = 0; offset < numSamples; offset += kEventChunk) {
		int32_t const chunk = std::min(kEventChunk, numSamples - offset);
		processDueEvents(now + offset);
		for (Track& track : tracks) {
			renderTrack(track, input + offset, chunk, buffer.data() + offset);
		}
	}
}

} // namespace deluge::mlre
