#include "fwupdate.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <Update.h>

#include <array>
#include <vector>

#include "buttons.h"
#include "gui.h"
#include "pins.h"
#include "version.h"

namespace FwUpdate {
namespace {

// Not fw_v*.bin: that is the gear hobbing firmware for the same board.
constexpr char kPrefix[] = "voltmeter_v";
constexpr std::uint32_t kPromptTimeoutMs = 30000;
constexpr std::size_t kChunkBytes = 4096;
constexpr std::uint32_t kShowEvery = 65536;
constexpr Gui::Keys kNoKeys{nullptr, nullptr, nullptr};

using Version = std::array<int, 3>;

// "voltmeter_v0_6_0.bin" -> {0, 6, 0}
bool parse(String name, Version& v) {
  name.toLowerCase();
  if (!name.startsWith(kPrefix) || !name.endsWith(".bin")) return false;
  return sscanf(name.c_str() + strlen(kPrefix), "%d_%d_%d", &v[0], &v[1], &v[2]) == 3;
}

String newestImage() {
  String best;
  Version bestVersion{};
  File root = SD.open("/");
  if (!root) return best;
  for (File e = root.openNextFile(); e; e = root.openNextFile()) {
    Version v;
    if (e.isDirectory() || !parse(e.name(), v)) continue;
    if (best.isEmpty() || v > bestVersion) {
      best = e.name();
      bestVersion = v;
    }
  }
  return best;
}

bool confirmed(const String& name) {
  Gui::Keys keys;
  keys.up = nullptr;
  keys.ok = "UPDATE";
  keys.down = "SKIP";
  Gui::message("FIRMWARE ON SD CARD", (name + "\nRUNNING: V" FW_VERSION_STRING).c_str(),
               Gui::Tone::Warn, keys);
  Buttons::waitRelease();
  for (const std::uint32_t start = millis(); millis() - start < kPromptTimeoutMs; delay(10)) {
    const Buttons::Event e = Buttons::poll();
    if (e == Buttons::Event::OkShort) return true;
    if (e == Buttons::Event::Down) return false;
  }
  return false;
}

// Returns nullptr on success, otherwise the reason.
const char* install(const String& path) {
  File file = SD.open(path, FILE_READ);
  if (!file) return "CANNOT READ THE FILE";
  const std::uint32_t size = file.size();
  if (file.peek() != 0xE9) return "NOT A FIRMWARE FILE";  // ESP32 image magic
  if (!Update.begin(size)) return "FILE DOES NOT FIT";
  std::vector<std::uint8_t> buffer(kChunkBytes);
  for (std::uint32_t written = 0; written < size;) {
    if (written % kShowEvery == 0) {
      char detail[48];
      snprintf(detail, sizeof(detail), "%lu %%\nKEEP THE POWER ON",
               (unsigned long)(written * 100ULL / size));
      Gui::message("UPDATING", detail, Gui::Tone::Accent, kNoKeys);
    }
    const std::size_t n = file.read(buffer.data(), buffer.size());
    if (n == 0 || n > buffer.size()) {
      Update.abort();
      return "SD CARD READ ERROR";
    }
    if (Update.write(buffer.data(), n) != n) {
      Update.abort();
      return "FLASH WRITE ERROR";
    }
    written += n;
  }
  return Update.end() ? nullptr : "FILE IS DAMAGED";  // verifies the image
}

void updateFromCard() {
  const String name = newestImage();
  if (name.isEmpty() || !confirmed(name)) return;
  const String path = "/" + name;
  if (const char* error = install(path)) {
    Serial.printf("[FW] %s: %s (%s)\n", name.c_str(), error, Update.errorString());
    Gui::message("UPDATE FAILED", (String(error) + "\nOLD FIRMWARE KEPT").c_str(),
                 Gui::Tone::Bad, kNoKeys);
    delay(4000);
    return;
  }
  SD.remove(path + ".bak");
  SD.rename(path, path + ".bak");  // do not ask again
  Gui::message("UPDATE COMPLETE", "RESTARTING", Gui::Tone::Good, kNoKeys);
  delay(1500);
  ESP.restart();
}

}  // namespace

void run() {
  const std::uint32_t start = millis();
  // A slow clock that every card takes. Without a card this costs one second.
  const bool mounted = SD.begin(Pins::SD_CS, SPI, 4000000);
  Serial.printf("[FW] SD card: %s, %lu ms\n", mounted ? "found" : "none",
                (unsigned long)(millis() - start));
  if (mounted) updateFromCard();
  SD.end();
  pinMode(Pins::SD_CS, OUTPUT);
  digitalWrite(Pins::SD_CS, HIGH);
}

}  // namespace FwUpdate
