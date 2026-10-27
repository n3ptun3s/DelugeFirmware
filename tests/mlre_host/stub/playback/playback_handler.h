#pragma once
#include <cstdint>
struct PlaybackHandler {
	bool clock = false;
	float tpt = 0;
	int64_t startTime = 0;
	bool isEitherClockActive() { return clock; }
	float getTimePerInternalTickFloat() { return tpt; }
	int64_t getCurrentInternalTickCount(uint32_t* rem);
};
extern PlaybackHandler playbackHandler;
