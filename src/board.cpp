#include "board.h"

#include <SPI.h>
#include <driver/gpio.h>

#include "pins.h"

namespace Board {
namespace {
HW::ILI9341Display g_display(SPI, Pins::TFT_CS, Pins::TFT_DC, Pins::TFT_RST);
}

void begin() {
  pinMode(Pins::SD_CS, OUTPUT);
  digitalWrite(Pins::SD_CS, HIGH);
  SPI.begin(Pins::SCK, Pins::MISO, Pins::MOSI, -1);
  g_display.begin();
  // Weak, slow edges: the display traffic couples into the channels.
  for (const int pin : {Pins::SCK, Pins::MOSI, Pins::TFT_CS, Pins::TFT_DC})
    gpio_set_drive_capability((gpio_num_t)pin, GPIO_DRIVE_CAP_0);
  Serial.printf("[HW] display: %s\n",
                g_display.usesPsramFrameBuffer() ? "PSRAM frame" : "tiles");
}

HW::ILI9341Display& display() { return g_display; }

}  // namespace Board
