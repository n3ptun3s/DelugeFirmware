#include "hid/hid_sysex.h"
#include "gui/l10n/l10n.h"
#include "gui/menu_item/colour.h"
#include "gui/ui/ui.h"
#include "gui/ui_timer_manager.h"
#include "hid/buttons.h"
#include "hid/display/oled.h"
#include "hid/display/seven_segment.h"
#include "hid/led/indicator_leds.h"
#include "hid/led/pad_leds.h"
#include "hid/matrix/matrix_driver.h"
#include "hid/press_state.h"
#include "hid/surface_state.h"
#include "hid/turn_state.h"
#include "io/midi/midi_device.h"
#include "io/midi/midi_engine.h"
#include "io/midi/sysex.h"
#include "memory/general_memory_allocator.h"
#include "processing/engines/audio_engine.h"
#include "util/pack.h"
#include <cstring>

MIDICable* midiDisplayCable = nullptr;
int32_t midiDisplayUntil = 0;
uint8_t* oledDeltaImage = nullptr;
bool oledDeltaForce = true;

namespace {
constexpr int32_t kSurfaceIntervalMs = 33;
// Leaves room for note and clock messages going out behind the surface. The DIN ports' whole buffer is no bigger than
// this, so there's no subscribing over those: at 31250 baud, one update would take 200 ms.
constexpr size_t kSurfaceMinBufferSpace = 1024;

MIDICable* surfaceCable = nullptr;
uint32_t surfaceUntil = 0;
bool surfaceForce = true;
// Not touched by the audio routine, so these needn't take up internal RAM
PLACE_SDRAM_BSS HIDSysex::surface::Payload surfaceNow;
PLACE_SDRAM_BSS HIDSysex::surface::Payload surfaceSent;

constexpr int32_t kPressIntervalMs = 33;
constexpr size_t kPressMinBufferSpace = 256;

MIDICable* pressCable = nullptr;
uint32_t pressUntil = 0;
bool pressForce = true;
HIDSysex::presses::Payload pressSent;

constexpr int32_t kTurnIntervalMs = 33;
constexpr size_t kTurnMinBufferSpace = 256;

MIDICable* turnCable = nullptr;
uint32_t turnUntil = 0;
bool turnForce = true;
HIDSysex::turns::Payload turnSent;

static_assert(HIDSysex::presses::kNumPadRows == kDisplayHeight
              && HIDSysex::presses::kNumPadCols == kDisplayWidth + kSideBarWidth
              && HIDSysex::presses::kNumButtonCols == NUM_BUTTON_COLS
              && HIDSysex::presses::kNumButtonRows == NUM_BUTTON_ROWS);

void readPresses(HIDSysex::presses::Payload& out, HIDSysex::presses::Payload const& latch) {
	HIDSysex::presses::write(
	    out, latch, [](int32_t x, int32_t y) { return matrixDriver.isPadPressed(x, y); },
	    [](int32_t x, int32_t y) { return Buttons::isButtonPressed(deluge::hid::button::fromXY(x, y)); });
}

/// Returns false if nothing was sent, because the message wouldn't have fitted in the cable's buffer
bool sendPresses(MIDICable& cable, HIDSysex::presses::Payload& payload) {
	constexpr size_t kHeaderSize = 8;
	uint8_t reply[kHeaderSize + HIDSysex::presses::kPackedSize + 1] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x43, 0x01};
	pack_8bit_to_7bit(reply + kHeaderSize, HIDSysex::presses::kPackedSize, payload.data(),
	                  static_cast<int32_t>(payload.size()));
	reply[sizeof(reply) - 1] = 0xF7; // end of transmission
	if (cable.sendBufferSpace() <= sizeof(reply)) {
		return false;
	}
	cable.sendSysex(reply, sizeof(reply));
	return true;
}

/// Returns false if nothing was sent, because the message wouldn't have fitted in the cable's buffer
bool sendTurns(MIDICable& cable, HIDSysex::turns::Payload& payload) {
	constexpr size_t kHeaderSize = 8;
	uint8_t reply[kHeaderSize + HIDSysex::turns::kPackedSize + 1] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x44, 0x01};
	pack_8bit_to_7bit(reply + kHeaderSize, HIDSysex::turns::kPackedSize, payload.data(),
	                  static_cast<int32_t>(payload.size()));
	reply[sizeof(reply) - 1] = 0xF7; // end of transmission
	if (cable.sendBufferSpace() <= sizeof(reply)) {
		return false;
	}
	cable.sendSysex(reply, sizeof(reply));
	return true;
}

constexpr size_t kSurfaceHeaderSize = 8;
static_assert(kSurfaceHeaderSize + HIDSysex::surface::kMaxPackedSize + 1 <= sizeof(MidiEngine::sysex_fmt_buffer));
static_assert(HIDSysex::surface::kNumRows == kDisplayHeight
              && HIDSysex::surface::kNumCols == kDisplayWidth + kSideBarWidth
              && HIDSysex::surface::kNumLEDs == NUM_LED_COLS * NUM_LED_ROWS
              && HIDSysex::surface::kNumKnobs == NUM_LEVEL_INDICATORS);

HIDSysex::surface::CursorMode surfaceCursorMode() {
	switch (PadLEDs::flashCursor) {
	case FLASH_CURSOR_FAST:
		return HIDSysex::surface::CursorMode::FAST;
	case FLASH_CURSOR_SLOW:
		return HIDSysex::surface::CursorMode::SLOW;
	default:
		return HIDSysex::surface::CursorMode::OFF;
	}
}

void readSurface(HIDSysex::surface::Payload& out) {
	HIDSysex::surface::State const state{
	    .cursorSquares = PadLEDs::slowFlashSquares,
	    .cursorColours = PadLEDs::slowFlashColours,
	    .cursorExtraColumn = PadLEDs::slowFlashExtraColumn,
	    .cursorMode = surfaceCursorMode(),
	    .leds = indicator_leds::ledStates,
	    .knobLevels = indicator_leds::knobIndicatorLevels,
	    .knobBipolar = indicator_leds::knobIndicatorBipolar,
	    .mutedColour = deluge::gui::menu_item::mutedColourMenu.getRGB(),
	};
	HIDSysex::surface::write(out, state,
	                         [](int32_t x, int32_t y) { return PadLEDs::prepareColour(x, y, PadLEDs::image[y][x]); });
}

/// Returns false if nothing was sent, because the message wouldn't have fitted in the cable's buffer. Sending what does
/// fit would leave the receiver with half a message.
bool sendSurface(MIDICable& cable, HIDSysex::surface::Payload& payload) {
	uint8_t const reply_hdr[kSurfaceHeaderSize] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x42, 0x01};
	uint8_t* reply = midiEngine.sysex_fmt_buffer;
	memcpy(reply, reply_hdr, sizeof(reply_hdr));
	int32_t const packed = pack_8to7_rle(reply + sizeof(reply_hdr), HIDSysex::surface::kMaxPackedSize, payload.data(),
	                                     static_cast<int32_t>(payload.size()));
	if (packed <= 0) {
		return false;
	}
	reply[sizeof(reply_hdr) + packed] = 0xF7; // end of transmission
	int32_t const len = static_cast<int32_t>(sizeof(reply_hdr)) + packed + 1;
	if (cable.sendBufferSpace() <= static_cast<size_t>(len)) {
		return false;
	}
	cable.sendSysex(reply, len);
	return true;
}
} // namespace

void HIDSysex::sysexReceived(MIDICable& cable, uint8_t* data, int32_t len) {
	if (len < 3) {
		return;
	}
	// first three bytes are already used, next is command
	switch (data[1]) {
	case 0:
		requestOLEDDisplay(cable, data, len);
		break;

	case 1:
		request7SegDisplay(cable, data, len);
		break;

	case 2:
		readBlock(cable);
		break;

	case 3:
		requestSurface(cable, data, len);
		break;

	case 4:
		requestPresses(cable, data, len);
		break;

	case 5:
		requestTurns(cable, data, len);
		break;

	default:
		break;
	}
}

void HIDSysex::requestOLEDDisplay(MIDICable& cable, uint8_t* data, int32_t len) {
	//	if (data[4] == 0 or data[4] == 1) {
	if (data[2] == 0 or data[2] == 1) {
		// sendOLEDData(device, (data[4] == 1)); // Adjustting by -2 to correct for payload offset.
		sendOLEDData(cable, (data[2] == 1));
	}
	// else if (data[4] == 2 || data[4] == 3) {
	else if (data[2] == 2 || data[2] == 3) {
		// bool force = (data[4] == 3);
		bool force = (data[2] == 3);
		midiDisplayCable = &cable;
		// two seconds
		midiDisplayUntil = AudioEngine::audioSampleTimer + 2 * kSampleRate;
		if (display->haveOLED()) {
			if (force) {
				oledDeltaForce = true;
			}

			if (oledDeltaImage == nullptr) {
				oledDeltaImage = (uint8_t*)GeneralMemoryAllocator::get().allocMaxSpeed(
				    sizeof(uint8_t[OLED_MAIN_HEIGHT_PIXELS >> 3][OLED_MAIN_WIDTH_PIXELS]));
			}
		}
		sendDisplayIfChanged();
		if (force && display->have7SEG()) {
			send7SegData(cable);
		}
	}
	// else if (data[4] == 4) { // SWAP
	else if (data[2] == 4) { // SWAP
		deluge::hid::display::swapDisplayType();
		oledDeltaForce = true;
	}
}

void HIDSysex::sendDisplayIfChanged() {
	// NB: timer is only used for throttling, under good conditions sending
	// is driven by the display subsystem only
	uiTimerManager.unsetTimer(TimerName::SYSEX_DISPLAY);
	if (midiDisplayCable == nullptr || AudioEngine::audioSampleTimer > midiDisplayUntil) {
		return;
	}
	// not exact, but if more than half than the serial buffer is still full,
	// we need to slow down a little. (USB buffer is larger and should be consumed much quicker)
	if (midiDisplayCable->sendBufferSpace() < 512) {
		uiTimerManager.setTimer(TimerName::SYSEX_DISPLAY, 100);
		return;
	}

	if (display->haveOLED()) {
		sendOLEDDataDelta(*midiDisplayCable, false);
	}
	if (display->have7SEG()) {
		send7SegData(*midiDisplayCable);
	}
}

void HIDSysex::requestSurface(MIDICable& cable, uint8_t* data, int32_t len) {
	uint8_t const mode = data[2];
	if (mode == 0) {
		// Leaves a subscription as it is, including what it last sent
		readSurface(surfaceNow);
		sendSurface(cable, surfaceNow);
	}
	else if (mode == 2 || mode == 3) {
		if (mode == 3 || surfaceCable != &cable) {
			surfaceForce = true;
		}
		surfaceCable = &cable;
		// two seconds
		surfaceUntil = AudioEngine::audioSampleTimer + 2 * kSampleRate;
		// Renewing a subscription mustn't get around the throttling
		if (surfaceForce || !uiTimerManager.isTimerSet(TimerName::SYSEX_SURFACE)) {
			sendSurfaceIfChanged();
		}
	}
}

void HIDSysex::sendSurfaceIfChanged() {
	uiTimerManager.unsetTimer(TimerName::SYSEX_SURFACE);
	if (surfaceCable == nullptr) {
		return;
	}
	if (surfaceCable->connectionFlags == 0) {
		// Unplugged. Forget the cable, so that whatever is plugged in next starts out with everything
		surfaceCable = nullptr;
		return;
	}
	if (static_cast<int32_t>(surfaceUntil - AudioEngine::audioSampleTimer) < 0) {
		return; // Not renewed. No timer, so no more work until the next request
	}
	uiTimerManager.setTimer(TimerName::SYSEX_SURFACE, kSurfaceIntervalMs);

	if (surfaceCable->sendBufferSpace() < kSurfaceMinBufferSpace) {
		return;
	}

	readSurface(surfaceNow);
	if (!surfaceForce && surfaceNow == surfaceSent) {
		return;
	}
	if (sendSurface(*surfaceCable, surfaceNow)) {
		surfaceSent = surfaceNow;
		surfaceForce = false;
	}
}

void HIDSysex::requestPresses(MIDICable& cable, uint8_t* data, int32_t len) {
	uint8_t const mode = data[2];
	if (mode == 0) {
		// Leaves a subscription as it is, including the taps it has yet to report
		presses::Payload now;
		readPresses(now, presses::Payload{});
		sendPresses(cable, now);
	}
	else if (mode == 2 || mode == 3) {
		bool const expired = static_cast<int32_t>(pressUntil - AudioEngine::audioSampleTimer) < 0;
		if (mode == 3 || pressCable != &cable || expired) {
			pressForce = true;
		}
		if (pressCable != &cable || expired) {
			presses::latched.fill(0); // Taps from before anyone was listening
		}
		pressCable = &cable;
		// two seconds
		pressUntil = AudioEngine::audioSampleTimer + 2 * kSampleRate;
		// Renewing a subscription mustn't get around the throttling
		if (pressForce || !uiTimerManager.isTimerSet(TimerName::SYSEX_PRESSES)) {
			sendPressesIfChanged();
		}
	}
}

void HIDSysex::sendPressesIfChanged() {
	uiTimerManager.unsetTimer(TimerName::SYSEX_PRESSES);
	if (pressCable == nullptr) {
		return;
	}
	if (pressCable->connectionFlags == 0) {
		pressCable = nullptr; // Unplugged
		return;
	}
	if (static_cast<int32_t>(pressUntil - AudioEngine::audioSampleTimer) < 0) {
		return; // Not renewed. No timer, so no more work until the next request
	}
	uiTimerManager.setTimer(TimerName::SYSEX_PRESSES, kPressIntervalMs);

	if (pressCable->sendBufferSpace() < kPressMinBufferSpace) {
		return;
	}

	presses::Payload now;
	readPresses(now, presses::latched);
	if (!pressForce && now == pressSent) {
		presses::latched.fill(0);
		return;
	}
	if (sendPresses(*pressCable, now)) {
		pressSent = now;
		pressForce = false;
		presses::latched.fill(0);
	}
}

void HIDSysex::requestTurns(MIDICable& cable, uint8_t* data, int32_t len) {
	uint8_t const mode = data[2];
	if (mode == 0) {
		turns::Payload now = turns::counted;
		sendTurns(cable, now);
	}
	else if (mode == 2 || mode == 3) {
		bool const expired = static_cast<int32_t>(turnUntil - AudioEngine::audioSampleTimer) < 0;
		if (mode == 3 || turnCable != &cable || expired) {
			turnForce = true;
		}
		turnCable = &cable;
		// two seconds
		turnUntil = AudioEngine::audioSampleTimer + 2 * kSampleRate;
		// Renewing a subscription mustn't get around the throttling
		if (turnForce || !uiTimerManager.isTimerSet(TimerName::SYSEX_TURNS)) {
			sendTurnsIfChanged();
		}
	}
}

void HIDSysex::sendTurnsIfChanged() {
	uiTimerManager.unsetTimer(TimerName::SYSEX_TURNS);
	if (turnCable == nullptr) {
		return;
	}
	if (turnCable->connectionFlags == 0) {
		turnCable = nullptr; // Unplugged
		return;
	}
	if (static_cast<int32_t>(turnUntil - AudioEngine::audioSampleTimer) < 0) {
		return; // Not renewed. No timer, so no more work until the next request
	}
	uiTimerManager.setTimer(TimerName::SYSEX_TURNS, kTurnIntervalMs);

	if (turnCable->sendBufferSpace() < kTurnMinBufferSpace) {
		return;
	}

	turns::Payload now = turns::counted;
	if (!turnForce && now == turnSent) {
		return;
	}
	if (sendTurns(*turnCable, now)) {
		turnSent = now;
		turnForce = false;
	}
}

void HIDSysex::sendOLEDData(MIDICable& cable, bool rle) {
	if (display->haveOLED()) {
		const int32_t data_size = 768;
		const int32_t max_packed_size = 922;
		// 		uint8_t reply_hdr[5] = {0xf0, 0x7d, 0x02, 0x40, rle ? 0x01_u8 : 0x00_u8};
		uint8_t reply_hdr[8] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x40, rle ? 0x01_u8 : 0x00_u8};
		uint8_t* reply = midiEngine.sysex_fmt_buffer;
		// 		memcpy(reply, reply_hdr, 5);
		memcpy(reply, reply_hdr, 8); //
		                             //		reply[5] = 0; // nominally 32*data[5] is start pos for a delta
		reply[8] = 0;                // nominally 32*data[8] is start pos for a delta //

		int32_t packed;
		if (rle) {
			packed =
			    //				pack_8to7_rle(reply + 6, max_packed_size,
			    // deluge::hid::display::OLED::oledCurrentImage[0], data_size);
			    pack_8to7_rle(reply + 9, max_packed_size, deluge::hid::display::OLED::oledCurrentImage[0], data_size);
		}
		else {
			//			packed = pack_8bit_to_7bit(reply + 6, max_packed_size,
			// deluge::hid::display::OLED::oledCurrentImage[0], 			                           data_size);
			packed = pack_8bit_to_7bit(reply + 9, max_packed_size, deluge::hid::display::OLED::oledCurrentImage[0],
			                           data_size); //
		}
		if (packed < 0) {
			display->popupTextTemporary("error: fail");
		}
		//		reply[6 + packed] = 0xf7; // end of transmission
		reply[9 + packed] = 0xf7;            // end of transmission
		                                     // 		device->sendSysex(reply, packed + 7); //
		cable.sendSysex(reply, packed + 10); //
	}
}

void HIDSysex::request7SegDisplay(MIDICable& cable, uint8_t* data, int32_t len) {
	if (data[2] == 0) { // was 4
		send7SegData(cable);
	}
}

void HIDSysex::send7SegData(MIDICable& cable) {
	if (display->have7SEG()) {
		// aschually 8 segments if you count the dot
		auto data = display->getLast();
		const int32_t packed_data_size = 5;
		//		uint8_t reply[12] = {0xf0, 0x7d, 0x02, 0x41, 0x00, 0x00};
		uint8_t reply[15] = {0xf0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x41, 0x00, 0x00};
		//  	pack_8bit_to_7bit(reply + 6, packed_data_size, data.data(), data.size());
		// int32_t pack_8bit_to_7bit(uint8_t* dst, int32_t dst_size, uint8_t* src, int32_t src_len);
		pack_8bit_to_7bit(reply + 9, packed_data_size, data.data(), data.size());
		//		reply[6 + packed_data_size] = 0xf7; // end of transmission
		reply[9 + packed_data_size] = 0xf7; // end of transmission
		                                    //		device->sendSysex(reply, packed_data_size + 7);
		cable.sendSysex(reply, packed_data_size + 10);
	}
}

void HIDSysex::sendOLEDDataDelta(MIDICable& cable, bool force) {
	const int32_t data_size = 768;
	const int32_t max_packed_size = 922;

	// The image to compare with is only allocated once a mirror has been asked for on an OLED - not if the request
	// came on a 7-segment unit that's since been swapped to OLED, or if the allocation failed
	if (oledDeltaImage == nullptr) {
		oledDeltaImage = (uint8_t*)GeneralMemoryAllocator::get().allocMaxSpeed(
		    sizeof(uint8_t[OLED_MAIN_HEIGHT_PIXELS >> 3][OLED_MAIN_WIDTH_PIXELS]));
		if (oledDeltaImage == nullptr) {
			return;
		}
		oledDeltaForce = true;
	}

	uint8_t* current = deluge::hid::display::OLED::oledCurrentImage[0];

	int32_t first_change = 9000;
	int32_t last_change = 0;
	int32_t* blkdata_new = (int32_t*)current;
	int32_t* blkdata_old = (int32_t*)oledDeltaImage;

	const int32_t word_size = data_size >> 2;

	if (force || oledDeltaForce) {
		first_change = 0;
		last_change = word_size - 1;
	}
	else {
		for (int32_t blk = 0; blk < word_size; blk++) {
			if (blkdata_new[blk] != blkdata_old[blk]) {
				if (first_change > blk) {
					first_change = blk;
				}
				last_change = blk;
			}
		}
	}

	if (first_change > word_size) {
		return;
	}

	int start = first_change / 2;
	int len = (last_change / 2) - start + 1;
	//	int8_t reply_hdr[5] = {0xf0, 0x7d, 0x02, 0x40, 0x02};
	uint8_t reply_hdr[8] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x40, 0x02};
	uint8_t* reply = midiEngine.sysex_fmt_buffer;
	memcpy(reply, reply_hdr, sizeof(reply_hdr));
	//	reply[5] = start;
	reply[sizeof(reply_hdr) + 0] = start;
	//  reply[6] = len;
	reply[sizeof(reply_hdr) + 1] = len;
	// 	int32_t packed = pack_8to7_rle(reply + 7, max_packed_size, current + 8 * start, 8 * len);
	int32_t packed = pack_8to7_rle(reply + 10, max_packed_size, current + 8 * start, 8 * len);
	if (packed <= 0) {
		return;
	}
	memcpy(oledDeltaImage + (8 * start), current + (8 * start), 8 * len);
	oledDeltaForce = false;
	// reply[7 + packed] = 0xf7; // end of transmission
	reply[10 + packed] = 0xf7; // end of transmission //
	// device->sendSysex(reply, packed + 8);
	cable.sendSysex(reply, packed + 11);
}

void HIDSysex::readBlock(MIDICable& cable) {
	const int32_t data_size = 768;
	const int32_t max_packed_size = 922;
	uint8_t reply_hdr[8] = {0xF0, 0x00, 0x21, 0x7B, 0x01, 0x02, 0x40, 0x00};
	uint8_t* reply = midiEngine.sysex_fmt_buffer;
	// 		memcpy(reply, reply_hdr, 5);
	memcpy(reply, reply_hdr, 8); //
	                             //		reply[5] = 0; // nominally 32*data[5] is start pos for a delta
	reply[8] = 0;                // nominally 32*data[8] is start pos for a delta //

	int32_t packed;

	//			packed = pack_8bit_to_7bit(reply + 6, max_packed_size,
	// deluge::hid::display::OLED::oledCurrentImage[0],
	uint8_t* srcBlock = (uint8_t*)smDeserializer.fileClusterBuffer; //  deluge::hid::display::OLED::oledCurrentImage[0];

	packed = pack_8bit_to_7bit(reply + 9, max_packed_size, srcBlock,
	                           data_size); //
	if (packed < 0) {
		display->popupTextTemporary("error: fail");
	}
	//		reply[6 + packed] = 0xf7; // end of transmission
	reply[9 + packed] = 0xf7;            // end of transmission
	                                     // 		device->sendSysex(reply, packed + 7); //
	cable.sendSysex(reply, packed + 10); //
}
