#include "meter.h"

#include <Preferences.h>

#include <algorithm>
#include <cmath>

#include "gui.h"
#include "pins.h"

namespace Meter {
namespace {

constexpr char kNamespace[] = "voltmeter";
constexpr int kFastDiv[] = {100, 200, 500, 1000, 2000, 5000, 10000};
constexpr int kSlowDiv[] = {5000, 10000, 20000, 50000};
constexpr int kFastCount = std::size(kFastDiv), kSlowCount = std::size(kSlowDiv);

Channel g_channels[Pins::INPUT_COUNT];

// Keys carry the GPIO number, so reordering Pins::INPUTS keeps the settings.
String key(char kind, int i) { return String(kind) + Pins::INPUTS[i].gpio; }

// Input circuit: 8.2k in series, then 1k to GND and 15k to 3.3 V (937.5 ohm to 0.206 V).
constexpr float kSeriesOhms = 8200.0f;
constexpr float kInputOhms = kSeriesOhms + 937.5f;
constexpr float kOpenVolts = 0.206f;       // at an open terminal
constexpr float kNominalZeroVolts = 1.78f;  // probes shorted, + pin at 3.2 V under load
constexpr float kMinAmps = 10e-6f;         // below this the part counts as open

void applyPins(int i) {
  const Channel& c = g_channels[i];
  if (c.view == View::Output && c.signal != Output::Signal::Off) {
    Output::drive(i, c.signal, c.hz, c.duty);
    return;
  }
  Output::release(i);
  Adc::setPin(i, c.partner >= 0 && c.drives ? Adc::Pin::DriveHigh : Adc::Pin::Input);
}

void clearPair(int i) {
  Channel& c = g_channels[i];
  if (c.partner < 0 && !needsPair(c.view)) return;
  c.partner = -1;
  c.drives = false;
  c.view = View::Digital;
}

// Stored pairs must fit together, otherwise two pins could be driven for nothing.
bool pairValid(int i) {
  const Channel& c = g_channels[i];
  if (c.partner < 0 || c.partner >= Pins::INPUT_COUNT || c.partner == i) return false;
  const Channel& other = g_channels[c.partner];
  const int plus = c.drives ? i : c.partner, minus = c.drives ? c.partner : i;
  return other.partner == i && other.view == c.view && other.drives != c.drives &&
         canDrive(plus) && canBeMinus(minus);
}

}  // namespace

void begin() {
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    g_channels[i].color = i % Gui::kColors;
    g_channels[i].timebase = i == 0 ? 3 : 1;
    g_channels[i].ratio = Pins::INPUTS[i].ratio;
    g_channels[i].offsetMv = Pins::INPUTS[i].offsetMv;
  }
  Preferences p;
  if (p.begin(kNamespace, true)) {
    for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
      Channel& c = g_channels[i];
      const float ratio = p.getFloat(key('r', i).c_str(), c.ratio);
      const float offset = p.getFloat(key('o', i).c_str(), c.offsetMv);
      if (std::isfinite(ratio)) c.ratio = std::clamp(ratio, kMinRatio, kMaxRatio);
      if (std::isfinite(offset)) c.offsetMv = std::clamp(offset, -kMaxOffsetMv, kMaxOffsetMv);
      c.view = (View)std::min<int>(p.getUChar(key('v', i).c_str(), 0), kViews - 1);
      c.color = std::min<int>(p.getUChar(key('c', i).c_str(), c.color), Gui::kColors - 1);
      c.timebase = std::min<int>(p.getUChar(key('t', i).c_str(), c.timebase), timebases(i) - 1);
      c.autoRange = p.getUChar(key('a', i).c_str(), 0) != 0;
      c.partner = (int)p.getUChar(key('p', i).c_str(), 0) - 1;
      c.drives = p.getUChar(key('d', i).c_str(), 0) != 0;
      const float zero = p.getFloat(key('Z', i).c_str(), 0.0f);
      if (std::isfinite(zero)) c.zeroV = zero;
      c.hz = std::clamp<int>(p.getInt(key('f', i).c_str(), c.hz), Output::kMinHz, Output::kMaxHz);
      c.duty = std::clamp<int>(p.getUChar(key('y', i).c_str(), c.duty), Output::kMinDuty,
                               Output::kMaxDuty);
    }
    p.end();
  }
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    Channel& c = g_channels[i];
    if (c.view == View::Output && !canDrive(i)) c.view = View::Digital;
    if (!needsPair(c.view)) {
      c.partner = -1;
      c.drives = false;
    }
  }
  bool valid[Pins::INPUT_COUNT];
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) valid[i] = pairValid(i);
  for (int i = 0; i < Pins::INPUT_COUNT; ++i)
    if (!valid[i]) clearPair(i);
}

void start() {
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    applyLogicLevels(i);
    if (g_channels[i].partner >= 0) applyPins(i);
  }
}

void releaseAll() {
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    Channel& c = g_channels[i];
    clearPair(i);
    if (c.view == View::Output) c.view = View::Digital;
    c.signal = Output::Signal::Off;
    applyPins(i);
  }
}

void reload() {
  for (Channel& c : g_channels) c = Channel{};
  begin();
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) clearPair(i);
  start();
}

void update() {
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    Channel& c = g_channels[i];
    const Adc::Reading& r = Adc::reading(i);
    c.state = r.state;
    c.volts = toVolts(i, r.mv);
    const float step = c.volts - c.smooth;
    c.smooth = std::fabs(step) > 0.1f ? c.volts : c.smooth + step * 0.25f;
    const float lo = toVolts(i, r.loMv), hi = toVolts(i, r.hiMv);
    c.minV = c.hasRange ? std::min(c.minV, lo) : lo;
    c.maxV = c.hasRange ? std::max(c.maxV, hi) : hi;
    c.hasRange = true;
  }
}

Channel& channel(int i) { return g_channels[i]; }

void save(int i) {
  const Channel& c = g_channels[i];
  Preferences p;
  if (!p.begin(kNamespace, false)) return;
  p.putFloat(key('r', i).c_str(), c.ratio);
  p.putFloat(key('o', i).c_str(), c.offsetMv);
  p.putUChar(key('v', i).c_str(), (std::uint8_t)c.view);
  p.putUChar(key('c', i).c_str(), c.color);
  p.putUChar(key('t', i).c_str(), c.timebase);
  p.putUChar(key('a', i).c_str(), c.autoRange);
  p.putUChar(key('p', i).c_str(), (std::uint8_t)(c.partner + 1));
  p.putUChar(key('d', i).c_str(), c.drives);
  p.putFloat(key('Z', i).c_str(), c.zeroV);
  p.putInt(key('f', i).c_str(), c.hz);
  p.putUChar(key('y', i).c_str(), (std::uint8_t)c.duty);
  p.end();
}

void resetRange(int i) { g_channels[i].hasRange = false; }

void applyLogicLevels(int i) {
  const Channel& c = g_channels[i];
  const auto raw = [&](float volts) {
    return Adc::toRaw(i, volts * 1000.0f / c.ratio - c.offsetMv);
  };
  Adc::setLogicLevels(i, raw(kLogicLow), raw(kLogicHigh));
}

bool canDrive(int i) { return i != 0; }  // GPIO35 has no output driver
void applyOutput(int i) { applyPins(i); }

bool canBeMinus(int i) {
  return !Pins::INPUTS[i].pulledUp &&
         std::fabs(g_channels[i].ratio / Pins::INPUTS[i].ratio - 1.0f) < 0.05f;
}

void setView(int i, View view, int partner) {
  bool changed[Pins::INPUT_COUNT] = {};
  for (const int k : {i, partner}) {
    if (k < 0) continue;
    const int old = g_channels[k].partner;
    if (old >= 0) {
      clearPair(old);
      changed[old] = true;
    }
    clearPair(k);
    g_channels[k].signal = Output::Signal::Off;
    changed[k] = true;
  }
  g_channels[i].view = view;
  if (needsPair(view)) {
    g_channels[partner].view = view;
    g_channels[i].partner = partner;
    g_channels[partner].partner = i;
    g_channels[i].drives = true;
  }
  for (int k = 0; k < Pins::INPUT_COUNT; ++k) {
    if (!changed[k]) continue;
    applyPins(k);
    resetRange(k);
    save(k);
  }
}

PairResult pair(int i) {
  PairResult r;
  const bool drives = g_channels[i].drives;
  r.plus = drives ? i : g_channels[i].partner;
  r.minus = drives ? g_channels[i].partner : i;
  const Channel& c = g_channels[r.minus];
  r.zeroed = c.zeroV > 0;
  const float zero = r.zeroed ? c.zeroV : kNominalZeroVolts;
  const auto amps = [](float volts) { return (volts - kOpenVolts) / kInputOhms; };
  const float drive = zero + kSeriesOhms * amps(zero);  // voltage of the + pin
  const float current = amps(c.smooth);
  r.open = current < kMinAmps;
  if (r.open) return r;
  r.volts = std::max(0.0f, drive - kSeriesOhms * current - c.smooth);
  r.ohms = r.volts / current;
  r.closed = r.ohms < kClosedOhms;
  return r;
}

bool zeroPair(int i) {
  const int minus = g_channels[i].drives ? g_channels[i].partner : i;
  const float volts = g_channels[minus].smooth;
  if (std::fabs(volts - kNominalZeroVolts) > 0.2f) return false;
  g_channels[minus].zeroV = volts;
  save(minus);
  return true;
}

float toVolts(int i, float pinMv) {
  return (pinMv + g_channels[i].offsetMv) / 1000.0f * g_channels[i].ratio;
}
float rawToVolts(int i, float raw) { return toVolts(i, Adc::toMillivolts(i, raw)); }

int timebases(int i) { return i == 0 ? kFastCount : kSlowCount; }
int timeDivUs(int i) {
  const int t = g_channels[i].timebase;
  return i == 0 ? kFastDiv[t] : kSlowDiv[t];
}

}  // namespace Meter
