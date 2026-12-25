#pragma once
// Board wiring (main_board_v1.12). See CLAUDE.md for the pins that must not be used.

namespace Pins {

// ILI9341 on SPI, shared with the SD card. Only the card uses MISO.
constexpr int TFT_CS = 13;
constexpr int TFT_DC = 33;
constexpr int TFT_RST = -1;
constexpr int SCK = 26;
constexpr int MOSI = 32;
constexpr int MISO = 25;

// The card is read at power-up only (firmware update); after that CS stays HIGH
// so that an inserted card keeps off the bus.
constexpr int SD_CS = 14;

// Front buttons (input-only pins, external 10k pull-ups, active LOW)
constexpr int BTN_UP = 36;
constexpr int BTN_OK = 39;
constexpr int BTN_DOWN = 34;

// Voltmeter channels, in screen order.
struct Input {
  int gpio;
  const char* where;  // connector pin, shown on screen
  float ratio = 1.0f;     // defaults for the settings of the channel
  float offsetMv = 0.0f;
  bool pulledUp = false;  // about 10k to 3.3 V on the module
};
// Defaults for 8.2k in series, 1k to GND and 15k to 3.3 V.
constexpr float kDivider = 9.747f, kDividerMv = -220.0f;
constexpr Input INPUTS[] = {
    {35, "IDC 10", kDivider, kDividerMv},  // ADC1
    {27, "IDC 7", kDivider, kDividerMv},   // ADC2, also CN1-CN3 pin 3
    {15, "IDC 9", kDivider, kDividerMv},   // ADC2, also CN1-CN3 pin 4
    {4, "IDC 11", kDivider, kDividerMv},   // ADC2, buzzer R6/Q1 must stay unpopulated
    {2, "IDC 12", kDivider, kDividerMv},   // ADC2, strap: LOW/open while flashing over USB
    // ADC2. STRAP: must be HIGH or open at every reset, see CLAUDE.md. Defaults for
    // 8.2k in series and the module pull-up: 1 + 8.2/10, and -3300 * 8.2 / 18.2 mV.
    {12, "IDC 8", 1.82f, -1487.0f, true},
};
constexpr int INPUT_COUNT = sizeof(INPUTS) / sizeof(INPUTS[0]);

}  // namespace Pins
