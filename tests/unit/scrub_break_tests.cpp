#include "CppUTest/TestHarness.h"
#include "model/clip/scrub_break.h"

using scrub_break::pickRow;

namespace {
bool anyRow(int32_t) {
	return true;
}
} // namespace

TEST_GROUP(ScrubBreakTests){};

TEST(ScrubBreakTests, complexityZeroKeepsTheOrder) {
	for (int32_t roll = 0; roll < 100; roll++) {
		CHECK_EQUAL(3, pickRow(3, 8, 0, 0, roll, 50, 5, anyRow));
	}
}

TEST(ScrubBreakTests, fullAnchorLocksTheRow) {
	for (int32_t roll = 0; roll < 100; roll++) {
		CHECK_EQUAL(3, pickRow(3, 8, 100, 100, 0, roll, 5, anyRow));
	}
}

TEST(ScrubBreakTests, replacementIsNeverTheRowItself) {
	for (uint32_t pick = 0; pick < 256; pick++) {
		int32_t const row = pickRow(3, 8, 100, 0, 0, 99, pick, anyRow);
		CHECK(row != 3);
		CHECK(row >= 0 && row < 8);
	}
}

TEST(ScrubBreakTests, everyOtherRowCanBePicked) {
	bool seen[8] = {};
	for (uint32_t pick = 0; pick < 7; pick++) {
		seen[pickRow(0, 8, 100, 0, 0, 99, pick, anyRow)] = true;
	}
	for (int32_t i = 1; i < 8; i++) {
		CHECK(seen[i]);
	}
}

TEST(ScrubBreakTests, onlySlicesStandIn) {
	auto const onlyFive = [](int32_t i) { return i == 5; };
	CHECK_EQUAL(5, pickRow(1, 8, 100, 0, 0, 99, 200, onlyFive));
}

TEST(ScrubBreakTests, noOtherSliceKeepsTheRow) {
	auto const none = [](int32_t) { return false; };
	CHECK_EQUAL(1, pickRow(1, 8, 100, 0, 0, 99, 200, none));
}
