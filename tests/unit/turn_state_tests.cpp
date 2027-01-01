#include "CppUTest/TestHarness.h"
#include "hid/turn_state.h"
#include "util/pack.h"

using namespace HIDSysex::turns;

TEST_GROUP(TurnStateTests){void setup() override{counted = Payload{kVersion};
}
}
;

// The offsets are spelled out as numbers here on purpose: they are what clients of the protocol use
TEST(TurnStateTests, everyEncoderHasItsOwnCounter) {
	for (size_t i = 0; i < 6; i++) {
		counted = Payload{kVersion};
		add(i, 3);
		CHECK_EQUAL(1, counted[0]);
		for (size_t byte = 1; byte < 7; byte++) {
			CHECK_EQUAL(byte == 1 + i ? 3 : 0, counted[byte]);
		}
	}
}

TEST(TurnStateTests, countersWrapAroundBothWays) {
	add(0, -1);
	CHECK_EQUAL(255, counted[1]);
	add(0, 2);
	CHECK_EQUAL(1, counted[1]);
	for (int32_t i = 0; i < 100; i++) {
		add(5, 100);
	}
	CHECK_EQUAL(10000 % 256, counted[6]);
	CHECK_EQUAL(0, counted[5]);
	CHECK_EQUAL(1, counted[0]);
}

TEST(TurnStateTests, aTurnPutBackCountsOnce) {
	add(1, -7); // Taken, but the card is busy
	add(1, 7);  // Put back
	CHECK_EQUAL(0, counted[2]);
	add(1, -7); // Taken again
	CHECK_EQUAL(249, counted[2]);
}

TEST(TurnStateTests, packsToTheSizeTheMessageLeavesForIt) {
	Payload in;
	in.fill(0xFF);
	std::array<uint8_t, kPackedSize> packed;
	CHECK_EQUAL(8, packed.size());
	CHECK_EQUAL(8, pack_8bit_to_7bit(packed.data(), packed.size(), in.data(), in.size()));
	for (uint8_t byte : packed) {
		CHECK(byte < 0x80);
	}
	Payload unpacked;
	CHECK_EQUAL(7, unpack_7bit_to_8bit(unpacked.data(), unpacked.size(), packed.data(), packed.size()));
	CHECK(in == unpacked);
}
