#include "CppUTest/TestHarness.h"
#include "model/clip/scrub_pitch.h"

namespace {
constexpr uint16_t kMajor = 0b101010110101;      // 0 2 4 5 7 9 11
constexpr uint16_t kMinor = 0b010110101101;      // 0 2 3 5 7 8 10
constexpr uint16_t kPentatonic = 0b001010010101; // 0 2 4 7 9
} // namespace

TEST_GROUP(ScrubPitch){};

TEST(ScrubPitch, majorUpAndDown) {
	CHECK_EQUAL(64, scrub_pitch::shiftInKey(60, 2, kMajor, 0));  // C to E
	CHECK_EQUAL(72, scrub_pitch::shiftInKey(60, 7, kMajor, 0));  // An octave
	CHECK_EQUAL(59, scrub_pitch::shiftInKey(60, -1, kMajor, 0)); // C to B below
	CHECK_EQUAL(48, scrub_pitch::shiftInKey(60, -7, kMajor, 0));
	CHECK_EQUAL(65, scrub_pitch::shiftInKey(64, 1, kMajor, 0)); // E to F, a semitone
}

TEST(ScrubPitch, minorWithRoot) {
	// A minor: A B C D E F G
	CHECK_EQUAL(60, scrub_pitch::shiftInKey(57, 2, kMinor, 9));  // A to C
	CHECK_EQUAL(55, scrub_pitch::shiftInKey(57, -1, kMinor, 9)); // A to G
	CHECK_EQUAL(53, scrub_pitch::shiftInKey(55, -1, kMinor, 9)); // G to F
}

TEST(ScrubPitch, offScaleKeepsItsDistance) {
	CHECK_EQUAL(63, scrub_pitch::shiftInKey(61, 1, kMajor, 0)); // C# moves like C, to D#
}

TEST(ScrubPitch, pentatonic) {
	CHECK_EQUAL(5, scrub_pitch::scaleSize(kPentatonic));
	CHECK_EQUAL(72, scrub_pitch::shiftInKey(60, 5, kPentatonic, 0));
	CHECK_EQUAL(57, scrub_pitch::shiftInKey(60, -1, kPentatonic, 0));
}

TEST(ScrubPitch, intervals) {
	CHECK(scrub_pitch::intervalInKey(7, kMajor));
	CHECK(scrub_pitch::intervalInKey(-12, kMajor));
	CHECK(!scrub_pitch::intervalInKey(6, kMajor));
	CHECK(scrub_pitch::intervalInKey(-5, kMajor)); // A fourth down is a fifth up, mod 12
}
