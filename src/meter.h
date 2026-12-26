#pragma once
// Input readings scaled to volts, min/max, and the stored channel settings.

#include "adc.h"
#include "output.h"

namespace Meter {

constexpr float kMinRatio = 0.1f, kMaxRatio = 100.0f;
constexpr float kMaxOffsetMv = 2000.0f;
// Logic probe levels (volts after RATIO): 3.3 V CMOS / TTL.
constexpr float kLogicLow = 0.8f, kLogicHigh = 2.0f;

enum class View : std::uint8_t { Digital, Analog, Scope, Probe, Continuity, Diode, Output };
constexpr int kViews = 7;
// These two need a pair of channels: one drives the part, the other measures.
constexpr bool needsPair(View v) { return v == View::Continuity || v == View::Diode; }

struct Channel {
  // Stored settings. volts = (pin mV + offsetMv) / 1000 * ratio
  float ratio = 1.0f;
  float offsetMv = 0.0f;
  View view = View::Digital;
  std::uint8_t color = 0;     // index into the Gui palette
  std::uint8_t timebase = 0;  // index, see timeDivUs()
  bool autoRange = false;     // scope: fit the signal instead of the full range
  int partner = -1;           // the other channel of a pair
  bool drives = false;        // this one is the + side
  float zeroV = 0;            // - side: volts with the probes shorted, 0 = not zeroed
  int hz = 1000;              // output signal
  int duty = 50;              // percent, for PWM

  // Not stored: after a reset every output is off until the user turns it on.
  Output::Signal signal = Output::Signal::Off;

  float volts = 0;
  float smooth = 0;       // volts with less noise, follows steps at once
  float minV = 0, maxV = 0;
  bool hasRange = false;  // minV / maxV are valid
  Adc::State state = Adc::State::Low;
};

void begin();   // loads the settings
void start();   // applies them to the inputs; call after Adc::begin(), which resets the pins
void update();  // call after Adc::update() returned true
Channel& channel(int i);
void save(int i);
void resetRange(int i);
void applyLogicLevels(int i);  // call after changing ratio or offset

// --- Continuity and diode test ---
// The + pin is driven to 3.3 V: 8.2k -> part -> 8.2k -> divider of the - channel,
// at most about 180 uA. The - channel measures the voltage at its own terminal,
// and the current follows from its input resistance.

// CH1 cannot be +. The - side needs the standard divider, so not CH6.
bool canBeMinus(int i);

// For the remote control. releaseAll() turns every channel into an input without
// storing it. reload() goes back to the stored settings; outputs stay off and
// pairs, which would drive a pin, are not restored.
void releaseAll();
void reload();

bool canDrive(int i);     // the channel can be an output
void applyOutput(int i);  // call after changing signal, hz or duty

// Sets the view. A pair view needs `partner`; `i` becomes the + side. Channels
// that lose their partner go back to Digital. Saves everything that changed.
void setView(int i, View view, int partner = -1);

struct PairResult {
  int plus = 0, minus = 0;
  bool zeroed = false;
  bool open = true;     // no current: volts and ohms are not valid
  bool closed = false;  // continuity: below kClosedOhms
  float volts = 0;      // across the part
  float ohms = 0;
};
constexpr float kClosedOhms = 1000.0f;
PairResult pair(int i);
bool zeroPair(int i);  // probes shorted; false when there is no contact

float toVolts(int i, float pinMv);
float rawToVolts(int i, float raw);

int timebases(int i);
int timeDivUs(int i);  // scope time per division

}  // namespace Meter
