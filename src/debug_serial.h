#pragma once
// Serial test hooks (115200 baud).
//   u / d / o / l : UP, DOWN, OK short, OK long
//   v             : print all readings (format in app.cpp, printValues)
//   p             : screenshot, run-length encoded RGB565:
//                   "@@FRAME 320 240 <bytes>\n" + <bytes> of [count u8][rgb565 u16 LE]
//   S             : toggle simulated test signals (off after a reset; cards show SIM)
//   C<ch> <ratio> <offset mV>\n : store the calibration of a channel, answers @@CAL or @@ERR
//   R             : reboot

namespace DebugSerial {

// Reads pending characters. Returns an injected key: 'u','d','o','l' or 0.
char poll();

// True once after a 'v' arrived.
bool valuesRequested();

}  // namespace DebugSerial
