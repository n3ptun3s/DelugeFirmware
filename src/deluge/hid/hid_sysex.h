#include "definitions_cxx.hpp"
#include "io/midi/midi_device_manager.h"

namespace HIDSysex {
void requestOLEDDisplay(MIDICable& cable, uint8_t* data, int32_t len);
void request7SegDisplay(MIDICable& cable, uint8_t* data, int32_t len);
void sysexReceived(MIDICable& cable, uint8_t* data, int32_t len);
void sendOLEDData(MIDICable& cable, bool rle);
void sendOLEDDataDelta(MIDICable& cable, bool force);
void send7SegData(MIDICable& cable);
void sendDisplayIfChanged();
void requestSurface(MIDICable& cable, uint8_t* data, int32_t len);
void sendSurfaceIfChanged();
void requestPresses(MIDICable& cable, uint8_t* data, int32_t len);
void sendPressesIfChanged();
void requestTurns(MIDICable& cable, uint8_t* data, int32_t len);
void sendTurnsIfChanged();
void readBlock(MIDICable& cable);
} // namespace HIDSysex
