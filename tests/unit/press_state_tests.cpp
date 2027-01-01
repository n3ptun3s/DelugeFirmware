#include "CppUTest/TestHarness.h"
#include "hid/press_state.h"
#include "util/pack.h"

using namespace HIDSysex::presses;

namespace {
bool none(size_t x, size_t y) {
	return false;
}
} // namespace

TEST_GROUP(PressStateTests){};

// The offsets are spelled out as numbers here on purpose: they are what clients of the protocol use
TEST(PressStateTests, everyPadAndButtonHasItsOwnBit) {
	Payload out;
	for (size_t i = 0; i < 144; i++) {
		write(out, Payload{}, [i](size_t x, size_t y) { return x + y * 18 == i; }, none);
		CHECK_EQUAL(1, out[0]);
		for (size_t byte = 1; byte < 24; byte++) {
			CHECK_EQUAL(byte == 1 + i / 8 ? 1 << (i % 8) : 0, out[byte]);
		}
	}
	for (size_t i = 0; i < 36; i++) {
		write(out, Payload{}, none, [i](size_t x, size_t y) { return x + y * 9 == i; });
		for (size_t byte = 1; byte < 24; byte++) {
			CHECK_EQUAL(byte == 19 + i / 8 ? 1 << (i % 8) : 0, out[byte]);
		}
	}
}

TEST(PressStateTests, latchedTapsAreReportedAlongWithWhatsHeld) {
	Payload latch{};
	setPad(latch, 17, 7);
	setButton(latch, 8, 3);
	Payload out;
	write(out, latch, [](size_t x, size_t y) { return x == 0 && y == 0; }, none);
	CHECK_EQUAL(0x01, out[1]);
	CHECK_EQUAL(0x80, out[18]);
	CHECK_EQUAL(0x08, out[23]);
	CHECK_EQUAL(0, latch[0]); // The version is written to the message, not the latch
}

TEST(PressStateTests, fakeButtonsAreIgnored) {
	Payload latch{};
	setButton(latch, 9, 0);
	setButton(latch, 0, 4);
	CHECK(latch == Payload{});
}

TEST(PressStateTests, packsToTheSizeTheMessageLeavesForIt) {
	Payload in;
	in.fill(0xFF);
	std::array<uint8_t, kPackedSize> packed;
	CHECK_EQUAL(28, packed.size());
	CHECK_EQUAL(28, pack_8bit_to_7bit(packed.data(), packed.size(), in.data(), in.size()));
	for (uint8_t byte : packed) {
		CHECK(byte < 0x80);
	}
	Payload unpacked;
	CHECK_EQUAL(24, unpack_7bit_to_8bit(unpacked.data(), unpacked.size(), packed.data(), packed.size()));
	CHECK(in == unpacked);
}
