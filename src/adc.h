#pragma once
// Continuous sampling of all Pins::INPUTS on core 0.
//  - Input 0 (GPIO35, ADC1): 100 kS/s by DMA.
//  - The others (ADC2): 2.5 kS/s each, paced by a timer.
// Every input has a ring buffer (for the scope) and 40 ms block averages.

#include <cstdint>

namespace Adc {

enum class State : std::uint8_t { Ok, Low, High };  // Low/High: outside the ADC range

struct Reading {
  float mv = 0;            // average of the last 40 ms block, at the GPIO pin
  float raw = 0;
  float loMv = 0, hiMv = 0;  // lowest / highest block average since the previous update()
  State state = State::Low;
};

bool begin();

// Fetches finished blocks. Returns true when reading() has new values.
bool update();
const Reading& reading(int input);

float rate(int input);      // samples per second
int ringSize(int input);

// Copies the newest n samples (raw, oldest first). Returns the count copied.
int capture(int input, std::uint16_t* out, int n);

// While frozen the ring buffers and the pulse counters stand still.
void freeze(bool on);

float toMillivolts(int input, float raw);
int toRaw(int input, float mv);

// Rising edges, counted on every sample: LOW is <= rawLow, HIGH is >= rawHigh.
void setLogicLevels(int input, int rawLow, int rawHigh);
std::uint32_t pulses(int input);
void clearPulses(int input);

// Health of the sampling since power-up; both should stay near 0:
// slow conversions not finished in time, and DMA buffer overruns.
std::uint32_t missed();
std::uint32_t overruns();

// What a pin does besides being measured. Not possible on input 0 (GPIO35 is
// input only).
enum class Pin : std::uint8_t { Input, DriveHigh };
void setPin(int input, Pin mode);

// Test signals instead of the ADC (for checking the screens without wiring).
void simulate(bool on);
bool simulated();

}  // namespace Adc
