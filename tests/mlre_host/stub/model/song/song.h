#pragma once
#include <cstdint>
struct Song {
	uint32_t getSixteenthNoteLength() { return 24; }
	uint32_t getQuarterNoteLength() { return 96; }
	uint32_t getBarLength() { return 384; }
};
extern Song* currentSong;
