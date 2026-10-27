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

#include "definitions_cxx.hpp"
#include "dsp/stereo_sample.h"
#include <cstdint>
#include <span>

/// A small softcut-style tape engine for the mlre mode: six tracks, each a mono 16-bit buffer in SDRAM with one
/// play/record head. Heads can jump (cut) to one of 16 steps, loop a range of steps, run at octave-shifted speeds in
/// either direction, and overdub in place with feedback. Jumps and loop wraps are crossfaded.
///
/// Everything here runs on the main thread: the UI calls in between audio renders, so no locking is needed.
namespace deluge::mlre {

constexpr int32_t kNumTracks = 6;
constexpr int32_t kNumSteps = 16;
constexpr int32_t kNumPatterns = 4;
constexpr int32_t kNumRecalls = 4;
constexpr int32_t kMaxPatternEvents = 256;
constexpr int32_t kTrackSeconds = 16;
constexpr uint32_t kTrackBufferSamples = kSampleRate * kTrackSeconds;
constexpr int32_t kFadeSamples = 256;
constexpr int32_t kMinOctave = -3;
constexpr int32_t kMaxOctave = 3;

enum class InputSource : uint8_t { IN_SUM, IN_LEFT, IN_RIGHT, RESAMPLE, NUM };
enum class Quantize : uint8_t { OFF, SIXTEENTH, EIGHTH, QUARTER, BAR, NUM };
enum class TrackState : uint8_t { EMPTY, ARMED, RECORDING_FRESH, LOOPING };

enum class EventType : uint8_t {
	// Performance events, recorded into patterns
	CUT,     // a = step
	LOOP,    // a = first step, b = last step (inclusive)
	OCTAVE,  // a = octave - kMinOctave
	REVERSE, // a = 0 / 1
	PLAY,
	STOP,
	// Internal, never recorded
	REC_BEGIN,
	REC_END,
};

struct Event {
	uint32_t time;
	EventType type;
	uint8_t track;
	uint8_t a;
	uint8_t b;
};

struct Pattern {
	enum class State : uint8_t { EMPTY, ARMED, RECORDING, PLAYING, STOPPED };
	State state = State::EMPTY;
	uint16_t numEvents = 0;
	uint16_t playIndex = 0;
	uint32_t startTime = 0;
	uint32_t length = 0;
	Event events[kMaxPatternEvents];
};

struct TrackSnapshot {
	bool playing;
	bool reversed;
	int8_t octave;
	uint8_t loopFirst;
	uint8_t loopLast;
	uint8_t step;
};

struct Recall {
	bool used = false;
	TrackSnapshot tracks[kNumTracks];
};

struct Track {
	int16_t* buffer = nullptr;
	TrackState state = TrackState::EMPTY;
	uint32_t length = 0;    // Recorded length in samples
	uint32_t recPos = 0;    // Write position while recording fresh
	uint32_t recTarget = 0; // Auto-stop length for a fresh recording, 0 = until stopped
	double pos = 0;
	double fadePos = 0;
	int32_t fadeRemaining = 0;
	int32_t lastWriteIndex = -1;
	uint8_t loopFirst = 0;
	uint8_t loopLast = kNumSteps - 1;
	int8_t octave = 0;
	bool reversed = false;
	bool playing = false;
	bool overdub = false;
	float gain = 0.f; // Ramps towards 1 / 0 on play / stop so starts and stops don't click
	uint8_t recBars = 1;
	float level = 0.8f;
	float pan = 0.f;
	float feedback = 0.9f;
	float cutoff = 1.f; // Normalised, 1 = filter bypassed
	// TPT state variable filter, low-pass output
	float a1 = 1.f, a2 = 0.f, a3 = 0.f;
	float ic1 = 0.f, ic2 = 0.f;

	[[nodiscard]] bool hasAudio() const { return state == TrackState::LOOPING && length > 0; }
	[[nodiscard]] int32_t currentStep() const;
};

class MlreEngine {
public:
	// Called from the UI
	void cut(int32_t track, int32_t step);
	void loop(int32_t track, int32_t first, int32_t last);
	void setOctave(int32_t track, int32_t octave);
	void setReversed(int32_t track, bool reversed);
	void setPlaying(int32_t track, bool playing);
	/// Rec button: arms / ends a fresh recording on an empty track, toggles overdub on a looping one.
	/// Returns false if no memory could be allocated for the track.
	bool recordPress(int32_t track);
	void clearTrack(int32_t track);
	void setCutoff(int32_t track, float cutoff);

	void patternPress(int32_t pattern, bool clear);
	void recallPress(int32_t recall, bool clear);

	[[nodiscard]] bool anyBufferAllocated() const;
	void freeAll();

	/// Mix all tracks into the song's output buffer. Reads the codec input or the song's own output as record source.
	void render(std::span<StereoSample> buffer);

	Track tracks[kNumTracks];
	Pattern patterns[kNumPatterns];
	Recall recalls[kNumRecalls];
	InputSource inputSource = InputSource::IN_SUM;
	Quantize quantize = Quantize::SIXTEENTH;

private:
	void userEvent(Event event);
	void schedule(Event event);
	void apply(const Event& event, uint32_t lateBy = 0);
	void processDueEvents(uint32_t now);
	void recordIntoPatterns(const Event& event);
	void jump(Track& track, double newPos, uint32_t lateBy = 0);
	void finishFreshRecording(Track& track);
	/// Time of the next grid line. A press just after a line counts for that line, so with allowLate the result can
	/// lie slightly in the past.
	[[nodiscard]] uint32_t nextGridTime(Quantize grid, bool allowLate) const;
	[[nodiscard]] uint32_t gridLengthSamples(Quantize grid) const;
	void renderTrack(Track& track, const float* input, int32_t numSamples, StereoSample* out);

	static constexpr int32_t kQueueSize = 64;
	Event queue[kQueueSize];
	int32_t queueCount = 0;
};

extern MlreEngine engine;

} // namespace deluge::mlre
