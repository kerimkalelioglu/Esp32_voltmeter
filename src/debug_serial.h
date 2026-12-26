#pragma once
// Serial test hooks (115200 baud).
//   u / d / o / l : UP, DOWN, OK short, OK long
//   v             : print all readings (format in app.cpp, printValues)
//   p             : screenshot, run-length encoded RGB565:
//                   "@@FRAME 320 240 <bytes>\n" + <bytes> of [count u8][rgb565 u16 LE]
//   S             : toggle simulated test signals (off after a reset; cards show SIM)
//   C<ch> <ratio> <offset mV>\n : store the calibration of a channel, answers @@CAL or @@ERR
//   O<ch> <signal 0..4> <Hz> <duty %>\n : drive a channel in the OUTPUT view (OFF, LOW, HIGH,
//                   SQUARE, PWM), answers @@OUT or @@ERR
//   W<ssid>\t<password>\n : store the Wi-Fi network, answers @@WIFI or @@ERR
//   :<command>\n  : remote control, see remote.h; answers one line of JSON
//   R             : reboot

namespace DebugSerial {

// Reads pending characters. Returns an injected key: 'u','d','o','l' or 0.
char poll();

// A remote control line, or nullptr. Nothing else is read until lineDone().
const char* line();
void lineDone();

// True once after a 'v' arrived.
bool valuesRequested();

}  // namespace DebugSerial
