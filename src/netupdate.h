#pragma once
// Firmware update from a browser over Wi-Fi. Wi-Fi and ADC2 exclude each other,
// so this is a mode of its own: the board restarts into it and nothing is
// measured or driven until it restarts again.

namespace NetUpdate {

// Restarts the board into the update mode.
[[noreturn]] void restartInto();

// In setup(), before the sampling starts: does nothing after a normal start,
// otherwise runs the update mode and restarts the board at the end.
void runIfRequested();

// Network settings, kept in NVS.
bool saveNetwork(const char* ssid, const char* password);

}  // namespace NetUpdate
