// Multi-channel DC voltmeter on main_board_v1.12 (ESP32-WROVER). See CLAUDE.md.
//
// Arduino IDE: board "ESP32 Wrover Module", partition scheme "Default
// 4MB with spiffs" (has the OTA slots the SD card update needs).

#include <Arduino.h>

#include "src/adc.h"
#include "src/app.h"
#include "src/board.h"
#include "src/buttons.h"
#include "src/fwupdate.h"
#include "src/gui.h"
#include "src/meter.h"
#include "src/netupdate.h"
#include "src/version.h"

// The anti-aliased rasterizer keeps its working buffers on the caller's stack;
// the default 8 KiB loop stack is not enough.
SET_LOOP_TASK_STACK_SIZE(32768);

void setup() {
  Serial.setRxBufferSize(1024);  // a remote control line may arrive while drawing
  Serial.begin(115200);
  Serial.println("\n[MAIN] Voltmeter v" FW_VERSION_STRING);
  Board::begin();
  Buttons::begin();
  NetUpdate::runIfRequested();
  FwUpdate::run();
  Meter::begin();
  if (!Adc::begin()) {
    Serial.println("[MAIN] ADC init failed");
    Gui::message("ADC ERROR", "INIT FAILED", Gui::Tone::Bad, {nullptr, nullptr, nullptr});
    while (true) delay(1000);
  }
  Meter::start();
}

void loop() { App::run(); }
