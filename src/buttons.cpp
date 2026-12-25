#include "buttons.h"

#include "debug_serial.h"
#include "pins.h"

namespace Buttons {
namespace {

constexpr std::uint32_t kDebounceMs = 30;
constexpr std::uint32_t kRepeatDelayMs = 450;
constexpr std::uint32_t kRepeatMs = 110;
constexpr std::uint32_t kFastAfterMs = 2000;
constexpr std::uint32_t kFastRepeatMs = 45;
constexpr std::uint32_t kLongPressMs = 800;

struct Key {
  int pin;
  bool raw = false;
  bool stable = false;
  std::uint32_t changedAt = 0;
  std::uint32_t pressedAt = 0;
  std::uint32_t nextRepeat = 0;
  bool longFired = false;
};

Key g_up{Pins::BTN_UP}, g_ok{Pins::BTN_OK}, g_down{Pins::BTN_DOWN};

// Returns +1 on a debounced press edge, -1 on a release edge, 0 otherwise.
int update(Key& k, std::uint32_t now) {
  const bool pressed = digitalRead(k.pin) == LOW;
  if (pressed != k.raw) {
    k.raw = pressed;
    k.changedAt = now;
  }
  if (now - k.changedAt < kDebounceMs || pressed == k.stable) return 0;
  k.stable = pressed;
  if (pressed) {
    k.pressedAt = now;
    k.nextRepeat = now + kRepeatDelayMs;
    k.longFired = false;
    return 1;
  }
  return -1;
}

bool repeatDue(Key& k, std::uint32_t now) {
  if (!k.stable || (std::int32_t)(now - k.nextRepeat) < 0) return false;
  const bool fast = now - k.pressedAt >= kFastAfterMs;
  k.nextRepeat = now + (fast ? kFastRepeatMs : kRepeatMs);
  return true;
}

QueueHandle_t g_events = nullptr;

Event scan() {
  const std::uint32_t now = millis();
  const int up = update(g_up, now);
  const int down = update(g_down, now);
  const int ok = update(g_ok, now);

  if (up > 0) return Event::Up;
  if (down > 0) return Event::Down;
  // A repeat waits until the previous event was handled, so nothing runs on
  // after the key is released.
  if (uxQueueMessagesWaiting(g_events) == 0) {
    if (repeatDue(g_up, now)) return Event::Up;
    if (repeatDue(g_down, now)) return Event::Down;
  }
  if (g_ok.stable && !g_ok.longFired && now - g_ok.pressedAt >= kLongPressMs) {
    g_ok.longFired = true;
    return Event::OkLong;
  }
  if (ok < 0) {
    const bool wasLong = g_ok.longFired;
    g_ok.longFired = false;
    if (!wasLong) return Event::OkShort;
  }
  return Event::None;
}

// Own task: drawing blocks the main loop for longer than a short key press.
void scanTask(void*) {
  for (;;) {
    const Event e = scan();
    if (e != Event::None) xQueueSend(g_events, &e, 0);
    delay(5);
  }
}

}  // namespace

void begin() {
  pinMode(Pins::BTN_UP, INPUT);
  pinMode(Pins::BTN_OK, INPUT);
  pinMode(Pins::BTN_DOWN, INPUT);
  g_events = xQueueCreate(8, sizeof(Event));
  xTaskCreatePinnedToCore(scanTask, "buttons", 2048, nullptr, 5, nullptr, 1);
}

Event poll() {
  switch (DebugSerial::poll()) {
    case 'u': return Event::Up;
    case 'd': return Event::Down;
    case 'o': return Event::OkShort;
    case 'l': return Event::OkLong;
    default: break;
  }
  Event e = Event::None;
  xQueueReceive(g_events, &e, 0);
  return e;
}

void waitRelease() {
  for (const int pin : {Pins::BTN_UP, Pins::BTN_OK, Pins::BTN_DOWN})
    while (digitalRead(pin) == LOW) delay(5);
  delay(2 * kDebounceMs);
  xQueueReset(g_events);
}

std::uint32_t repeatHeldMs() {
  const std::uint32_t now = millis();
  if (g_up.stable) return now - g_up.pressedAt;
  if (g_down.stable) return now - g_down.pressedAt;
  return 0;
}

}  // namespace Buttons
