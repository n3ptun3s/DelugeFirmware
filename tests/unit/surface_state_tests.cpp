#include "CppUTest/TestHarness.h"
#include "hid/surface_state.h"
#include "util/pack.h"
#include <cstring>

using namespace HIDSysex::surface;

namespace {

struct Source {
	std::array<uint8_t, kNumRows> squares{};
	std::array<uint8_t, kNumRows> colours{};
	std::array<bool, kNumLEDs> leds{};
	std::array<uint8_t, kNumKnobs> levels{};
	std::array<bool, kNumKnobs> bipolar{};

	[[nodiscard]] State state() const {
		return State{.cursorSquares = squares,
		             .cursorColours = colours,
		             .cursorExtraColumn = 255,
		             .cursorMode = CursorMode::SLOW,
		             .leds = leds,
		             .knobLevels = levels,
		             .knobBipolar = bipolar,
		             .mutedColour = RGB(11, 22, 33)};
	}
};

RGB black(size_t x, size_t y) {
	return RGB(0, 0, 0);
}

} // namespace

TEST_GROUP(SurfaceStateTests){};

// The offsets are spelled out as numbers here on purpose: they are what clients of the protocol use
TEST(SurfaceStateTests, padsGoRowByRowFromTheBottom) {
	Payload out;
	write(out, Source{}.state(), [](size_t x, size_t y) { return RGB(x, y, 200); });

	CHECK_EQUAL(464, out.size());
	CHECK_EQUAL(1, out[0]);
	for (size_t y = 0; y < 8; y++) {
		for (size_t x = 0; x < 18; x++) {
			size_t const pos = 1 + (x + y * 18) * 3;
			CHECK_EQUAL(x, out[pos]);
			CHECK_EQUAL(y, out[pos + 1]);
			CHECK_EQUAL(200, out[pos + 2]);
		}
	}
}

TEST(SurfaceStateTests, everythingElseIsWhereTheProtocolSaysItIs) {
	Source source;
	for (size_t y = 0; y < 8; y++) {
		source.squares[y] = 100 + y;
		source.colours[y] = y % 3;
	}
	source.leds[0] = true;
	source.leds[8 + 3 * 9] = true; // Last one: x 8, y 3
	source.levels = {128, 64};
	source.bipolar = {false, true};

	Payload out;
	write(out, source.state(), black);

	for (size_t y = 0; y < 8; y++) {
		CHECK_EQUAL(100 + y, out[433 + y]);
		CHECK_EQUAL(y % 3, out[441 + y]);
	}
	CHECK_EQUAL(255, out[449]);
	CHECK_EQUAL(2, out[450]);
	CHECK_EQUAL(0x01, out[451]);
	CHECK_EQUAL(0, out[452]);
	CHECK_EQUAL(0, out[453]);
	CHECK_EQUAL(0, out[454]);
	CHECK_EQUAL(0x08, out[455]);
	CHECK_EQUAL(128, out[456]);
	CHECK_EQUAL(64, out[457]);
	CHECK_EQUAL(0x02, out[458]);
	CHECK_EQUAL(0, out[459]);
	CHECK_EQUAL(11, out[460]);
	CHECK_EQUAL(22, out[461]);
	CHECK_EQUAL(33, out[462]);
	CHECK_EQUAL(0, out[463]);
}

// Every repeating pattern of two values up to 12 long, so all the mixes of short runs the RLE packer is bad at
TEST(SurfaceStateTests, packedSizeStaysWithinTheLimit) {
	int32_t largest = 0;
	for (uint32_t period = 1; period <= 12; period++) {
		for (uint32_t pattern = 0; pattern < (1u << period); pattern++) {
			Payload in;
			for (size_t i = 0; i < in.size(); i++) {
				in[i] = ((pattern >> (i % period)) & 1) ? 0xFF : 0x01;
			}
			std::array<uint8_t, kMaxPackedSize> packed;
			int32_t const size = pack_8to7_rle(packed.data(), packed.size(), in.data(), in.size());
			CHECK(size > 0);
			largest = std::max(largest, size);

			for (int32_t i = 0; i < size; i++) {
				CHECK(packed[i] < 0x80);
			}
			Payload unpacked;
			CHECK_EQUAL(464, unpack_7to8_rle(unpacked.data(), unpacked.size(), packed.data(), size));
			CHECK(in == unpacked);
		}
	}
	// The limit is a real one, not just generous
	CHECK(largest >= 464 * 4 / 3);
}
