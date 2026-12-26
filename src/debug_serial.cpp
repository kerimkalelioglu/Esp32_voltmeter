#include "debug_serial.h"

#include <Arduino.h>

#include "adc.h"
#include "board.h"
#include "meter.h"
#include "netupdate.h"
#include "pins.h"

namespace DebugSerial {
namespace {

bool g_values = false;
char g_key = 0;
char g_line[512];
bool g_hasLine = false;

std::uint16_t rgb565(std::uint32_t argb) {
  const std::uint32_t r = (argb >> 16) & 0xff, g = (argb >> 8) & 0xff, b = argb & 0xff;
  return (std::uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void dumpFrame() {
  const std::uint32_t* f = Board::display().frame();
  if (!f) {
    Serial.println("@@FRAME 0 0 0");
    return;
  }
  // Two passes (count, send) with a small buffer: a whole frame does not
  // always fit into one free block of internal RAM.
  constexpr int n = HW::ILI9341Display::WIDTH * HW::ILI9341Display::HEIGHT;
  std::uint8_t out[768];
  for (const bool send : {false, true}) {
    unsigned total = 0;
    std::size_t used = 0;
    for (int i = 0; i < n;) {
      const std::uint16_t c = rgb565(f[i]);
      int run = 1;
      while (i + run < n && run < 255 && rgb565(f[i + run]) == c) ++run;
      i += run;
      total += 3;
      if (!send) continue;
      out[used++] = (std::uint8_t)run;
      out[used++] = (std::uint8_t)(c & 0xff);
      out[used++] = (std::uint8_t)(c >> 8);
      if (used == sizeof(out) || i >= n) {
        Serial.write(out, used);
        used = 0;
      }
    }
    if (!send)
      Serial.printf("@@FRAME %d %d %u\n", HW::ILI9341Display::WIDTH, HW::ILI9341Display::HEIGHT,
                    total);
  }
  Serial.flush();
}

// "C<channel 1..6> <ratio> <offset mV>\n": stores the calibration of a channel.
void calibrate() {
  char line[48];
  Serial.setTimeout(500);
  line[Serial.readBytesUntil('\n', line, sizeof(line) - 1)] = 0;
  int channel = 0;
  float ratio = 0, offset = 0;
  if (sscanf(line, "%d %f %f", &channel, &ratio, &offset) != 3 || channel < 1 ||
      channel > Pins::INPUT_COUNT || !(ratio >= Meter::kMinRatio && ratio <= Meter::kMaxRatio) ||
      !(fabsf(offset) <= Meter::kMaxOffsetMv)) {
    Serial.println("@@ERR calibration");
    return;
  }
  Meter::Channel& c = Meter::channel(channel - 1);
  c.ratio = ratio;
  c.offsetMv = offset;
  Meter::save(channel - 1);
  Meter::resetRange(channel - 1);
  Meter::applyLogicLevels(channel - 1);
  Serial.printf("@@CAL %d %.4f %.1f\n", channel, ratio, offset);
}

// "O<channel 2..6> <signal 0..4> <Hz> <duty %>\n": for a channel in the OUTPUT view; not stored.
void setOutput() {
  char line[48];
  Serial.setTimeout(500);
  line[Serial.readBytesUntil('\n', line, sizeof(line) - 1)] = 0;
  int channel = 0, signal = 0, hz = 0, duty = 0;
  if (sscanf(line, "%d %d %d %d", &channel, &signal, &hz, &duty) != 4 || channel < 1 ||
      channel > Pins::INPUT_COUNT || Meter::channel(channel - 1).view != Meter::View::Output ||
      signal < 0 || signal >= Output::kSignals || hz < Output::kMinHz || hz > Output::kMaxHz ||
      duty < Output::kMinDuty || duty > Output::kMaxDuty) {
    Serial.println("@@ERR output");
    return;
  }
  Meter::Channel& c = Meter::channel(channel - 1);
  c.signal = (Output::Signal)signal;
  c.hz = hz;
  c.duty = duty;
  Meter::applyOutput(channel - 1);
  Serial.printf("@@OUT %d %d %d %d\n", channel, signal, hz, duty);
}

// "W<ssid>\t<password>\n": stores the network for the Wi-Fi update.
void setNetwork() {
  char line[112];
  Serial.setTimeout(500);
  line[Serial.readBytesUntil('\n', line, sizeof(line) - 1)] = 0;
  char* tab = strchr(line, '\t');
  if (tab) *tab = 0;
  const bool ok = tab && line[0] && NetUpdate::saveNetwork(line, tab + 1);
  Serial.println(ok ? "@@WIFI saved" : "@@ERR wifi");
}

void readLine() {
  Serial.setTimeout(500);
  g_line[Serial.readBytesUntil('\n', g_line, sizeof(g_line) - 1)] = 0;
  g_hasLine = true;
}

void drain() {
  while (!g_hasLine && Serial.available() > 0) {
    const int c = Serial.read();
    switch (c) {
      case 'u': case 'd': case 'o': case 'l': g_key = (char)c; return;
      case 'v': g_values = true; break;
      case 'p': dumpFrame(); break;
      case ':': readLine(); return;
      case 'C': calibrate(); break;
      case 'O': setOutput(); break;
      case 'W': setNetwork(); break;
      case 'S': Adc::simulate(!Adc::simulated()); break;
      case 'R': Serial.println("@@REBOOT"); Serial.flush(); delay(100); ESP.restart(); break;
      default: break;
    }
  }
}

}  // namespace

char poll() {
  drain();
  const char k = g_key;
  g_key = 0;
  return k;
}

const char* line() { return g_hasLine ? g_line : nullptr; }
void lineDone() { g_hasLine = false; }

bool valuesRequested() {
  const bool v = g_values;
  g_values = false;
  return v;
}

}  // namespace DebugSerial
