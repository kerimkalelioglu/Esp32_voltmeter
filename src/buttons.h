#pragma once
// UP / OK / DOWN front buttons.
//  - UP and DOWN fire on press and auto-repeat while held (faster after a while).
//  - OK fires OkShort on release, or OkLong once when held for 800 ms.

#include <Arduino.h>

#include <cstdint>

namespace Buttons {

enum class Event : std::uint8_t { None, Up, Down, OkShort, OkLong };

void begin();

// Next button event. The buttons are scanned in their own task.
Event poll();

// Waits until no button is pressed and forgets the events so far.
void waitRelease();

// How long the current UP/DOWN auto-repeat has been running (0 if none).
// Editors use it to grow the increment the longer a key is held.
std::uint32_t repeatHeldMs();

}  // namespace Buttons
