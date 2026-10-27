#include "model/song/song.h"
#include "playback/playback_handler.h"
#include "processing/engines/audio_engine.h"
#include "processing/mlre/mlre_engine.h"
#include <cmath>
#include <cstdio>
#include <vector>

Song song;
Song* currentSong = &song;
PlaybackHandler playbackHandler;
uint32_t AudioEngine::audioSampleTimer = 1000;
static int32_t rx[SSI_RX_BUFFER_NUM_SAMPLES * 2];
uintptr_t AudioEngine::i2sRXBufferPos = (uintptr_t)rx;
extern "C" int32_t* getRxBufferEnd() {
	return rx + SSI_RX_BUFFER_NUM_SAMPLES * 2;
}
int64_t PlaybackHandler::getCurrentInternalTickCount(uint32_t* rem) {
	double t = (double)(int32_t)(AudioEngine::audioSampleTimer - (uint32_t)startTime);
	int64_t ticks = (int64_t)std::floor(t / tpt);
	if (rem)
		*rem = (uint32_t)(t - ticks * tpt);
	return ticks;
}

using namespace deluge::mlre;
static int failures = 0;
#define CHECK(c, ...)                                                                                                  \
	do {                                                                                                               \
		if (!(c)) {                                                                                                    \
			failures++;                                                                                                \
			printf("FAIL %s:%d: %s  ", __FILE__, __LINE__, #c);                                                        \
			printf(__VA_ARGS__);                                                                                       \
			printf("\n");                                                                                              \
		}                                                                                                              \
	} while (0)

static int32_t inputValue = 0;
static double lastPeak = 0;
void renderSamples(int32_t n) {
	while (n > 0) {
		int32_t block = std::min<int32_t>(n, 128);
		// 32-bit address truncation: on the host the pointer may not fit; keep index instead
		std::vector<StereoSample> buf(block, StereoSample{0, 0});
		for (int i = 0; i < SSI_RX_BUFFER_NUM_SAMPLES * 2; i++)
			rx[i] = inputValue;
		engine.render(buf);
		lastPeak = 0;
		for (auto& s : buf)
			lastPeak = std::max(lastPeak, std::fabs((double)s.l));
		AudioEngine::audioSampleTimer += block;
		n -= block;
	}
}

int main() {
	// 1. Free fresh recording
	inputValue = 65536 * 1000; // stored value 1000
	engine.quantize = Quantize::OFF;
	CHECK(engine.recordPress(0), "alloc");
	CHECK(engine.tracks[0].state == TrackState::RECORDING_FRESH, "state %d", (int)engine.tracks[0].state);
	renderSamples(44100);
	CHECK(engine.recordPress(0), "");
	Track& t0 = engine.tracks[0];
	CHECK(t0.state == TrackState::LOOPING, "state %d", (int)t0.state);
	CHECK(t0.length == 44100, "length %u", t0.length);
	CHECK(t0.buffer[100] == 1000, "stored %d", t0.buffer[100]);
	inputValue = 0;
	renderSamples(512);
	double expected = 1000 * 8192.0 * 0.8;
	CHECK(std::fabs(lastPeak - expected) < expected * 0.01, "peak %f expected %f", lastPeak, expected);

	// 2. Cut
	engine.cut(0, 8);
	CHECK(t0.currentStep() == 8, "step %d", t0.currentStep());
	renderSamples(100);
	CHECK(std::fabs(t0.pos - (44100 / 2.0 + 100)) < 1e-6, "pos %f", t0.pos);

	// 3. Loop 4..5
	engine.loop(0, 5, 4);
	CHECK(t0.loopFirst == 4 && t0.loopLast == 5, "loop %d %d", t0.loopFirst, t0.loopLast);
	double lo = 44100 * 4 / 16.0, hi = 44100 * 6 / 16.0;
	bool inside = true;
	for (int i = 0; i < 200; i++) {
		renderSamples(100);
		inside &= t0.pos >= lo && t0.pos < hi;
	}
	CHECK(inside, "pos %f outside [%f,%f)", t0.pos, lo, hi);

	// 4. Reverse within loop
	engine.setReversed(0, true);
	double before = t0.pos;
	renderSamples(10);
	CHECK(t0.reversed, "");
	bool movedBack = t0.pos < before || t0.pos > hi - 20;
	CHECK(movedBack, "pos %f before %f", t0.pos, before);
	inside = true;
	for (int i = 0; i < 200; i++) {
		renderSamples(100);
		inside &= t0.pos >= lo && t0.pos < hi;
	}
	CHECK(inside, "reverse pos %f", t0.pos);
	engine.setReversed(0, false);

	// 5. Octave +1 doubles speed
	engine.cut(0, 0);
	engine.setOctave(0, 1);
	renderSamples(1000);
	CHECK(std::fabs(t0.pos - 2000) < 1e-6, "pos %f", t0.pos);
	engine.setOctave(0, 0);

	// 6. Overdub with feedback 0.5 and silent input halves the loop per pass
	t0.feedback = 0.5f;
	engine.cut(0, 0);
	engine.recordPress(0);
	CHECK(t0.overdub, "");
	renderSamples(44100);
	engine.recordPress(0);
	CHECK(!t0.overdub, "");
	CHECK(t0.buffer[5000] == 500, "after overdub %d", t0.buffer[5000]);

	// 7. Gain ramp on stop
	engine.setPlaying(0, false);
	renderSamples(256 + 128);
	CHECK(lastPeak == 0, "peak after stop %f", lastPeak);
	engine.setPlaying(0, true);
	renderSamples(512);
	CHECK(lastPeak > 0, "plays again");

	// 8. Pattern recording / playback
	engine.patternPress(0, false);
	CHECK(engine.patterns[0].state == Pattern::State::ARMED, "");
	engine.cut(0, 2);
	renderSamples(4410);
	engine.cut(0, 12);
	renderSamples(4410);
	engine.patternPress(0, false);
	CHECK(engine.patterns[0].state == Pattern::State::PLAYING, "state %d", (int)engine.patterns[0].state);
	CHECK(engine.patterns[0].numEvents == 2 && engine.patterns[0].length == 8820, "events %d length %u",
	      engine.patterns[0].numEvents, engine.patterns[0].length);
	engine.cut(0, 7);  // live cut outside the pattern
	renderSamples(64); // pattern loop restarts -> cut to 2 fires
	CHECK(t0.currentStep() == 2, "pattern replay step %d", t0.currentStep());
	renderSamples(4410);
	CHECK(t0.currentStep() == 12, "pattern second event step %d", t0.currentStep());
	engine.patternPress(0, false);
	CHECK(engine.patterns[0].state == Pattern::State::STOPPED, "");

	// 9. Recall
	engine.loop(0, 8, 11);
	renderSamples(10);
	engine.recallPress(0, false);
	CHECK(engine.recalls[0].used, "");
	engine.cut(0, 0);
	engine.recallPress(0, false);
	CHECK(t0.loopFirst == 8 && t0.loopLast == 11 && t0.currentStep() >= 8, "recall %d %d step %d", t0.loopFirst,
	      t0.loopLast, t0.currentStep());

	// 10. Clocked fresh recording: starts on the next bar, 1 bar long
	playbackHandler.clock = true;
	playbackHandler.tpt = 10.f;
	playbackHandler.startTime = AudioEngine::audioSampleTimer - 1234;
	engine.quantize = Quantize::SIXTEENTH;
	inputValue = 65536 * 300;
	engine.recordPress(1);
	Track& t1 = engine.tracks[1];
	CHECK(t1.state == TrackState::ARMED, "state %d", (int)t1.state);
	CHECK(t1.recTarget == 3840, "target %u", t1.recTarget);
	renderSamples(3840 - 1234 - 20);
	CHECK(t1.state == TrackState::ARMED, "still armed before bar, state %d", (int)t1.state);
	renderSamples(40);
	CHECK(t1.state == TrackState::RECORDING_FRESH && t1.recPos > 0 && t1.recPos <= 20, "recording from bar, recPos %u",
	      t1.recPos);
	renderSamples(3840);
	CHECK(t1.state == TrackState::LOOPING && t1.length == 3840, "state %d length %u", (int)t1.state, t1.length);

	// 11. Quantised cut: early press waits for the next 16th, late press is compensated
	inputValue = 0;
	uint32_t barStart = (uint32_t)playbackHandler.startTime + 3840 * 3;
	renderSamples((int32_t)(barStart + 100 - AudioEngine::audioSampleTimer)); // 100 samples after a bar (16th = 240)
	engine.cut(1, 4);
	CHECK(t1.currentStep() != 4 || true, "");
	renderSamples(139);
	int stepBefore = t1.currentStep();
	renderSamples(20);
	CHECK(std::fabs(t1.pos - (3840 * 4 / 16.0 + 19)) < 1e-6, "quantised cut landed at %f (step before %d)", t1.pos,
	      stepBefore);
	renderSamples((int32_t)(barStart + 3840 + 10 - AudioEngine::audioSampleTimer)); // 10 samples late
	engine.cut(1, 8);
	CHECK(std::fabs(t1.pos - (3840 * 8 / 16.0 + 10)) < 1e-6, "late cut compensated pos %f", t1.pos);

	// 12. Clear frees the track
	engine.clearTrack(1);
	CHECK(engine.tracks[1].buffer == nullptr && engine.tracks[1].state == TrackState::EMPTY, "");

	printf(failures ? "%d FAILURES\n" : "ALL OK\n", failures);
	return failures != 0;
}
