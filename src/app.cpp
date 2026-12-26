#include "app.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>

#include "adc.h"
#include "board.h"
#include "buttons.h"
#include "debug_serial.h"
#include "gui.h"
#include "meter.h"
#include "netupdate.h"
#include "pins.h"
#include "remote.h"
#include "version.h"
#include "wave.h"

namespace App {
namespace {

using Buttons::Event;
using Meter::View;
using Output::Signal;

static_assert(Pins::INPUT_COUNT == Gui::kCards);

constexpr std::uint32_t kRedrawMs = 200;
constexpr std::uint32_t kFullRedrawMs = 100;
constexpr std::uint32_t kRemoteRedrawMs = 500;  // leaves time for the commands
// The display traffic disturbs CH1, so its waveform is taken from this pause after drawing.
constexpr std::uint32_t kQuietUs = 40000;

enum class Screen : std::uint8_t { Main, Menu, Full, Partner, Notice };
enum Item : std::uint8_t {
  kFullScreen, kView, kColor, kNow, kMin, kMax, kRatio, kOffset, kTimeDiv, kRange, kReset,
  kZero, kSignal, kFrequency, kDuty,
  kWifiUpdate, kBack
};

Screen g_screen = Screen::Main;
bool g_editing = false;
bool g_hold = false;
int g_channel = 0;
int g_row = 0;
int g_top = 0;
View g_newView = View::Digital;    // VIEW row while editing, applied on SAVE
Signal g_newSignal = Signal::Off;  // the same for the SIGNAL row
const char* g_zeroText = "";       // result of the last ZERO
const char* g_notice = "";
std::uint32_t g_quietSince = 0;    // micros() at the end of the last drawing

// --- Text -------------------------------------------------------------------

int decimals(float v) {
  const float a = fabsf(v);
  return a < 10 ? 3 : a < 100 ? 2 : 1;
}

void formatVolts(char* out, std::size_t n, float v) {
  snprintf(out, n, "%.*f V", decimals(v), v);
}

void formatReading(char* out, std::size_t n, const Meter::Channel& c) {
  char v[20];
  formatVolts(v, sizeof(v), c.volts);
  const char* sign = c.state == Adc::State::Low ? "< " : c.state == Adc::State::High ? "> " : "";
  snprintf(out, n, "%s%s", sign, v);
}

void formatTimeDiv(char* out, std::size_t n, int us) {
  if (us < 1000) snprintf(out, n, "%d us", us);
  else snprintf(out, n, "%d ms", us / 1000);
}

const char* viewName(View v) {
  static const char* const kNames[] = {"DIGITAL",     "ANALOG",     "SCOPE",
                                       "LOGIC PROBE", "CONTINUITY", "DIODE TEST",
                                       "OUTPUT"};
  return kNames[(int)v];
}

const char* signalName(Signal s) {
  static const char* const kNames[] = {"OFF", "LOW", "HIGH", "SQUARE", "PWM"};
  return kNames[(int)s];
}

bool isWaveform(Signal s) { return s == Signal::Square || s == Signal::Pwm; }

void formatHz(char* out, std::size_t n, int hz) {
  if (hz < 1000) snprintf(out, n, "%d Hz", hz);
  else snprintf(out, n, "%.3f kHz", hz / 1000.0f);
}

// --- Channel views ----------------------------------------------------------

struct ViewText {
  char value[16], minText[20], maxText[20], pairText[40], ohms[20];
  char scaleTop[16], scaleBottom[16];
  char timeDiv[20], voltDiv[20], vpp[20], freq[20], duty[12], pulses[16];
};

// Largest "nice" scale end that is not above v, and how many parts divide it evenly.
float niceScale(float v, int& parts) {
  static const struct { float end; int parts; } kSteps[] = {
      {8, 4}, {6, 6}, {5, 5}, {4, 4}, {3, 3}, {2.5f, 5}, {2, 4}, {1.5f, 3}, {1, 5}};
  const float decade = powf(10, floorf(log10f(v * 1.001f)));
  for (const auto& step : kSteps) {
    if (step.end * decade <= v * 1.001f) {
      parts = step.parts;
      return step.end * decade;
    }
  }
  parts = 5;
  return decade;
}

float niceDiv(float v) {
  const float decade = powf(10, floorf(log10f(v)));
  for (const float s : {1.0f, 2.0f, 5.0f})
    if (s * decade >= v * 0.999f) return s * decade;
  return 10 * decade;
}

// Newest samples of a channel; for CH1 only undisturbed ones, if `windowUs` allows it.
int captureQuiet(int i, std::uint16_t* samples, int windowUs) {
  int n = Adc::ringSize(i);
  if (i == 0 && !g_hold && windowUs <= (int)kQuietUs) {
    while (micros() - g_quietSince < kQuietUs) delay(1);
    n = kQuietUs * 1e-6f * Adc::rate(i);
  }
  return Adc::capture(i, samples, n);
}

void addWave(int i, Gui::ChannelView& v, ViewText& t, int columns, int divs, float* lo,
             float* hi) {
  static std::uint16_t* samples = new std::uint16_t[Adc::ringSize(0)];
  static Wave::Trace trace;
  const Meter::Channel& c = Meter::channel(i);
  const int divUs = Meter::timeDivUs(i);
  const int n = captureQuiet(i, samples, lo ? divs * divUs * 3 / 2 : 0);
  const Wave::Stats st = Wave::analyse(samples, n, Adc::rate(i));

  if (!st.periodic) snprintf(t.freq, sizeof(t.freq), "--- Hz");
  else if (st.hz < 1000) snprintf(t.freq, sizeof(t.freq), "%.1f Hz", st.hz);
  else snprintf(t.freq, sizeof(t.freq), "%.3f kHz", st.hz / 1000);
  if (st.periodic) snprintf(t.duty, sizeof(t.duty), "%.0f %%", st.duty * 100);
  else snprintf(t.duty, sizeof(t.duty), "---");
  v.freq = t.freq;
  v.duty = t.duty;
  v.pulsing = st.periodic && Meter::rawToVolts(i, st.lo) <= Meter::kLogicLow &&
              Meter::rawToVolts(i, st.hi) >= Meter::kLogicHigh;
  if (!lo) {  // probe: noise between the logic levels is not a frequency
    if (!v.pulsing) v.freq = v.duty = "---";
    return;
  }

  Wave::trace(samples, n, divUs * 1e-6f * divs * Adc::rate(i) / columns, columns, st, trace);
  const float low = Meter::rawToVolts(i, st.lo), high = Meter::rawToVolts(i, st.hi);
  float perDiv, bottom = 0;
  v.divY = c.autoRange ? 8 : v.majors <= 4 ? v.majors * 2 : v.majors;
  if (c.autoRange) {
    perDiv = niceDiv(std::max((high - low) / 6, 0.01f * c.ratio));
    bottom = (roundf((low + high) / 2 / perDiv) - v.divY / 2) * perDiv;
  } else {
    perDiv = v.fullScale / v.divY;
  }
  const float span = perDiv * v.divY;
  if (c.autoRange) {
    v.majors = 4;  // grid of the card
    snprintf(t.scaleTop, sizeof(t.scaleTop), "%.3g V", bottom + span);
    snprintf(t.scaleBottom, sizeof(t.scaleBottom), "%.3g V", bottom);
  }
  for (int k = 0; k < trace.columns; ++k) {
    lo[k] = (Meter::rawToVolts(i, trace.lo[k]) - bottom) / span;
    hi[k] = (Meter::rawToVolts(i, trace.hi[k]) - bottom) / span;
  }
  v.lo = lo;
  v.hi = hi;
  v.columns = trace.columns;
  v.triggered = trace.triggered;
  formatTimeDiv(t.timeDiv, sizeof(t.timeDiv), divUs);
  if (perDiv < 1) snprintf(t.voltDiv, sizeof(t.voltDiv), "%g mV", roundf(perDiv * 1000));
  else snprintf(t.voltDiv, sizeof(t.voltDiv), "%g V", perDiv);
  snprintf(t.vpp, sizeof(t.vpp), "%.2f Vpp", high - low);
  v.timeDiv = t.timeDiv;
  v.voltDiv = t.voltDiv;
  v.vpp = t.vpp;
}

void formatOhms(char* out, std::size_t n, const Meter::PairResult& p) {
  if (p.open) strcpy(out, "---");
  else if (p.closed) strcpy(out, "< 1 kOhm");
  else if (p.ohms < 100000) snprintf(out, n, "%.1f kOhm", p.ohms / 1000);
  else strcpy(out, "> 100 kOhm");
}

void addPair(int i, Gui::ChannelView& v, ViewText& t) {
  const Meter::PairResult p = Meter::pair(i);
  const bool diode = Meter::channel(i).view == View::Diode;
  snprintf(t.pairText, sizeof(t.pairText), "CH%d+  CH%d-", p.plus + 1, p.minus + 1);
  snprintf(t.value, sizeof(t.value), "%.3f", p.volts);
  formatOhms(t.ohms, sizeof(t.ohms), p);
  v.pairText = t.pairText;
  v.ohms = t.ohms;
  v.open = p.open;
  v.closed = p.closed;
  v.zeroed = p.zeroed;
  v.state = diode ? "OL" : p.closed ? "CLOSED" : "OPEN";
  v.over = false;
  v.tag = Adc::simulated() ? "SIM" : p.zeroed ? nullptr : "NO ZERO";
}

void addOutput(int i, Gui::ChannelView& v, ViewText& t) {
  const Meter::Channel& c = Meter::channel(i);
  const int duty = c.signal == Signal::Pwm ? c.duty : 50;
  formatHz(t.freq, sizeof(t.freq), c.hz);
  snprintf(t.duty, sizeof(t.duty), "%d %%", duty);
  v.freq = t.freq;
  v.duty = t.duty;
  v.dutyFraction = duty / 100.0f;
  v.state = signalName(c.signal);
  v.active = c.signal != Signal::Off;
  v.waveform = isWaveform(c.signal);
  v.over = false;
  v.tag = Remote::active() ? "REMOTE" : "OUTPUT";
}

void makeView(int i, Gui::ChannelView& v, ViewText& t, int columns, int divs, float* lo,
              float* hi) {
  const Meter::Channel& c = Meter::channel(i);
  v.style = (Gui::Style)c.view;
  v.color = c.color;
  // Four digits fill a card; the minus sign takes the place of one.
  snprintf(t.value, sizeof(t.value), "%.*f", decimals(c.volts) - (c.volts < 0 ? 1 : 0), c.volts);
  v.value = t.value;
  v.volts = c.volts;
  // The scale ends below what the ADC can measure (about 3.1 V at the pin).
  v.fullScale = niceScale(std::max(Meter::toVolts(i, 3000.0f), 0.1f), v.majors);
  v.over = c.state == Adc::State::High || c.volts > v.fullScale * 1.002f;
  v.tag = Adc::simulated()              ? "SIM"
          : v.over                      ? "OVER"
          : Remote::active()            ? "REMOTE"
          : c.state == Adc::State::Low && c.view != View::Probe ? "LOW"
                                        : nullptr;
  snprintf(t.scaleTop, sizeof(t.scaleTop), "%g V", v.fullScale);
  strcpy(t.scaleBottom, "0");
  v.scaleTop = t.scaleTop;
  v.scaleBottom = t.scaleBottom;
  strcpy(t.minText, "-");
  strcpy(t.maxText, "-");
  if (c.hasRange) {
    formatVolts(t.minText, sizeof(t.minText), c.minV);
    formatVolts(t.maxText, sizeof(t.maxText), c.maxV);
  }
  v.minText = t.minText;
  v.maxText = t.maxText;
  if (c.view == View::Scope) {
    addWave(i, v, t, columns, divs, lo, hi);
  } else if (c.view == View::Probe) {
    addWave(i, v, t, 0, 0, nullptr, nullptr);
    v.logic = c.volts <= Meter::kLogicLow    ? Gui::Logic::Low
              : c.volts >= Meter::kLogicHigh ? Gui::Logic::High
                                             : Gui::Logic::Mid;
    snprintf(t.pulses, sizeof(t.pulses), "%lu", (unsigned long)Adc::pulses(i));
    v.pulses = t.pulses;
  } else if (Meter::needsPair(c.view)) {
    addPair(i, v, t);
  } else if (c.view == View::Output) {
    addOutput(i, v, t);
  }
}

void drawMain() {
  static float lo[Gui::kCards][Gui::kCardPlotW], hi[Gui::kCards][Gui::kCardPlotW];
  static ViewText text[Gui::kCards];
  Gui::ChannelView views[Gui::kCards];
  for (int i = 0; i < Gui::kCards; ++i)
    makeView(i, views[i], text[i], Gui::kCardPlotW, Gui::kCardDivX, lo[i], hi[i]);
  Gui::meter(views, g_channel, g_hold);
}

void drawFull() {
  static float lo[Gui::kFullPlotW], hi[Gui::kFullPlotW];
  static ViewText text;
  Gui::ChannelView view;
  makeView(g_channel, view, text, Gui::kFullPlotW, Gui::kFullDivX, lo, hi);
  Gui::full(g_channel, view, g_hold);
}

// --- Channel menu -----------------------------------------------------------

// Only the rows that mean something for the view of the channel.
int menuItems(Item* out) {
  int n = 0;
  const Meter::Channel& c = Meter::channel(g_channel);
  const View view = c.view;
  const bool pair = Meter::needsPair(view);
  for (int i = kFullScreen; i <= kBack; ++i) {
    if ((i == kTimeDiv || i == kRange) && view != View::Scope) continue;
    if (i == kZero && !pair) continue;
    if (i >= kNow && i <= kReset && (pair || view == View::Output)) continue;
    if (i == kSignal && view != View::Output) continue;
    if (i == kFrequency && !isWaveform(c.signal)) continue;
    if (i == kDuty && c.signal != Signal::Pwm) continue;
    out[n++] = (Item)i;
  }
  return n;
}

void drawMenu() {
  const Meter::Channel& c = Meter::channel(g_channel);
  char title[24], sub[48], now[24], lo[20] = "-", hi[20] = "-", ratio[16], offset[16], tdiv[20];
  char hz[20], duty[12];
  snprintf(title, sizeof(title), "CHANNEL %d", g_channel + 1);
  snprintf(sub, sizeof(sub), "IO%d   %s", Pins::INPUTS[g_channel].gpio,
           Pins::INPUTS[g_channel].where);
  formatReading(now, sizeof(now), c);
  if (c.hasRange) {
    formatVolts(lo, sizeof(lo), c.minV);
    formatVolts(hi, sizeof(hi), c.maxV);
  }
  snprintf(ratio, sizeof(ratio), "x %.3f", c.ratio);
  snprintf(offset, sizeof(offset), "%+.0f mV", c.offsetMv);
  formatTimeDiv(tdiv, sizeof(tdiv), Meter::timeDivUs(g_channel));
  formatHz(hz, sizeof(hz), c.hz);
  snprintf(duty, sizeof(duty), "%d %%", c.duty);

  Item items[kBack + 1];
  Gui::Row rows[kBack + 1];
  const int count = menuItems(items);
  for (int i = 0; i < count; ++i) {
    Gui::Row& r = rows[i];
    switch (items[i]) {
      case kFullScreen: r = {"FULL SCREEN"}; break;
      case kView: r = {"VIEW", viewName(g_editing ? g_newView : c.view)}; break;
      case kColor: r = {"COLOR", Gui::colorName(c.color), Gui::Tone::Normal, c.color}; break;
      case kNow:
        r = {"NOW", now, c.state == Adc::State::High ? Gui::Tone::Bad : Gui::Tone::Good};
        break;
      case kMin: r = {"MIN", lo, Gui::Tone::Accent}; break;
      case kMax: r = {"MAX", hi, Gui::Tone::Accent}; break;
      case kRatio: r = {"RATIO", ratio}; break;
      case kOffset: r = {"OFFSET AT PIN", offset}; break;
      case kTimeDiv: r = {"TIME / DIV", tdiv}; break;
      case kRange: r = {"SCOPE RANGE", c.autoRange ? "AUTO" : "FULL"}; break;
      case kReset: r = {"RESET MIN / MAX / COUNT"}; break;
      case kZero: r = {"ZERO (SHORT PROBES)", g_zeroText, Gui::Tone::Accent}; break;
      case kSignal: r = {"SIGNAL", signalName(g_editing ? g_newSignal : c.signal)}; break;
      case kFrequency: r = {"FREQUENCY", hz}; break;
      case kDuty: r = {"DUTY", duty}; break;
      case kWifiUpdate: r = {"WI-FI UPDATE", "V" FW_VERSION_STRING, Gui::Tone::Muted}; break;
      case kBack: r = {"BACK"}; break;
    }
  }
  if (Meter::needsPair(c.view)) {
    const Meter::PairResult p = Meter::pair(g_channel);
    snprintf(sub, sizeof(sub), "CH%d+  CH%d-", p.plus + 1, p.minus + 1);
  }
  Gui::ListView v;
  v.title = title;
  v.subtitle = sub;
  v.badge = Adc::simulated() ? "SIM" : g_hold ? "HOLD" : "LIVE";
  v.badgeTone = g_hold || Adc::simulated() ? Gui::Tone::Warn : Gui::Tone::Good;
  v.rows = rows;
  v.count = count;
  v.selected = g_row;
  v.top = g_top;
  v.editing = g_editing;
  if (g_editing) {
    v.keys.up = "+";
    v.keys.down = "-";
    v.keys.ok = "SAVE";
  }
  Gui::list(v);
}

// --- Second channel of a pair -----------------------------------------------

// Channels that can be the - side for g_channel; the last row is CANCEL.
int partners(int* out) {
  int n = 0;
  for (int i = 0; i < Pins::INPUT_COUNT; ++i)
    if (i != g_channel && Meter::canBeMinus(i)) out[n++] = i;
  return n;
}

void drawPartner() {
  int list[Pins::INPUT_COUNT];
  const int count = partners(list);
  static char names[Pins::INPUT_COUNT][16];
  Gui::Row rows[Pins::INPUT_COUNT + 1];
  for (int i = 0; i < count; ++i) {
    snprintf(names[i], sizeof(names[i]), "CH%d", list[i] + 1);
    rows[i] = {names[i], Pins::INPUTS[list[i]].where, Gui::Tone::Normal,
               Meter::channel(list[i]).color};
  }
  rows[count] = {"CANCEL"};
  char sub[48];
  snprintf(sub, sizeof(sub), "CH%d IS +, SELECT THE - CHANNEL", g_channel + 1);
  Gui::ListView v;
  v.title = viewName(g_newView);
  v.subtitle = sub;
  v.rows = rows;
  v.count = count + 1;
  v.selected = g_row;
  v.top = g_top;
  Gui::list(v);
}

void drawNotice() {
  Gui::Keys keys;
  keys.up = keys.down = nullptr;
  Gui::message("NOT POSSIBLE", g_notice, Gui::Tone::Warn, keys);
}

void openMenu() {
  g_screen = Screen::Menu;
  g_row = g_top = 0;
  g_zeroText = "";
}

// SAVE on the VIEW row.
void applyView() {
  const Meter::Channel& c = Meter::channel(g_channel);
  if (g_newView == View::Output && !Meter::canDrive(g_channel)) {
    g_notice = "CH1 IS INPUT ONLY.\nUSE CH2 - CH6.";
    g_screen = Screen::Notice;
    return;
  }
  if (!Meter::needsPair(g_newView)) {
    if (g_newView != c.view) Meter::setView(g_channel, g_newView);
    return;
  }
  if (g_newView == c.view) return;
  int list[Pins::INPUT_COUNT];
  const bool canDrive = Meter::canDrive(g_channel);
  if (!canDrive || partners(list) == 0) {
    g_notice = canDrive ? "NO OTHER CHANNEL WITH\nTHE STANDARD DIVIDER."
                        : "CH1 CANNOT BE THE + SIDE.\nSTART ON ANOTHER CHANNEL,\nTHEN SELECT CH1 AS -.";
    g_screen = Screen::Notice;
    return;
  }
  g_screen = Screen::Partner;
  g_row = g_top = 0;
}

void onPartner(Event e) {
  int list[Pins::INPUT_COUNT];
  const int count = partners(list);
  if (e == Event::Up) g_row = (g_row + count) % (count + 1);
  if (e == Event::Down) g_row = (g_row + 1) % (count + 1);
  if (e != Event::OkShort) return;
  if (g_row == count) {
    openMenu();
    return;
  }
  Meter::setView(g_channel, g_newView, list[g_row]);
  g_screen = Screen::Main;
}

void stepTimebase(int dir) {
  Meter::Channel& c = Meter::channel(g_channel);
  c.timebase = std::clamp(c.timebase + dir, 0, Meter::timebases(g_channel) - 1);
}

// The increment of a number grows the longer the key is held.
void edit(Item item, int dir) {
  Meter::Channel& c = Meter::channel(g_channel);
  const std::uint32_t held = Buttons::repeatHeldMs();
  const int scale = held > 6000 ? 1000 : held > 4000 ? 100 : held > 2000 ? 10 : 1;
  switch (item) {
    case kView:
      g_newView = (View)(((int)g_newView + dir + Meter::kViews) % Meter::kViews);
      break;
    case kColor: c.color = (c.color + dir + Gui::kColors) % Gui::kColors; break;
    case kTimeDiv: stepTimebase(dir); break;
    case kRange: c.autoRange = !c.autoRange; break;
    case kRatio: {
      const float next = roundf(c.ratio * 1000.0f + dir * scale) / 1000.0f;
      c.ratio = std::clamp(next, Meter::kMinRatio, Meter::kMaxRatio);
      break;
    }
    case kOffset:
      c.offsetMv = std::clamp(c.offsetMv + dir * (float)std::min(scale, 10),
                              -Meter::kMaxOffsetMv, Meter::kMaxOffsetMv);
      break;
    case kSignal:
      g_newSignal = (Signal)(((int)g_newSignal + dir + Output::kSignals) % Output::kSignals);
      break;
    case kFrequency: {
      // Snap to the step so that long presses end on round numbers.
      const int next = scale == 1 ? c.hz + dir : (c.hz / scale + dir) * scale;
      c.hz = std::clamp(next, Output::kMinHz, Output::kMaxHz);
      Meter::applyOutput(g_channel);
      break;
    }
    case kDuty:
      c.duty = std::clamp(c.duty + dir, Output::kMinDuty, Output::kMaxDuty);
      Meter::applyOutput(g_channel);
      break;
    default: break;
  }
}

void onMenu(Event e) {
  Item items[kBack + 1];
  const int count = menuItems(items);
  const Item item = items[g_row];
  if (g_editing) {
    if (e == Event::Up) edit(item, +1);
    if (e == Event::Down) edit(item, -1);
    if (e == Event::OkShort) {
      g_editing = false;
      if (item == kView) {
        applyView();
        return;
      }
      if (item == kSignal) {
        Meter::channel(g_channel).signal = g_newSignal;
        Meter::applyOutput(g_channel);
        return;
      }
      Meter::save(g_channel);
      if (item == kRatio || item == kOffset) {
        Meter::resetRange(g_channel);  // the old range used the old scale
        Meter::applyLogicLevels(g_channel);
      }
    }
    return;
  }
  if (e == Event::Up) g_row = (g_row + count - 1) % count;
  if (e == Event::Down) g_row = (g_row + 1) % count;
  g_top = std::clamp(g_top, g_row - Gui::kVisibleRows + 1, g_row);
  if (e != Event::OkShort) return;
  switch (item) {
    case kFullScreen: g_screen = Screen::Full; break;
    case kReset:
      Meter::resetRange(g_channel);
      Adc::clearPulses(g_channel);
      break;
    case kZero: g_zeroText = Meter::zeroPair(g_channel) ? "DONE" : "NO CONTACT"; break;
    case kWifiUpdate: NetUpdate::restartInto();
    case kBack: g_screen = Screen::Main; break;
    case kNow:
    case kMin:
    case kMax: break;
    default:
      g_newView = Meter::channel(g_channel).view;
      g_newSignal = Meter::channel(g_channel).signal;
      g_editing = true;
      break;
  }
}

// --- Events -----------------------------------------------------------------

void stepChannel(int dir) {
  g_channel = (g_channel + dir + Pins::INPUT_COUNT) % Pins::INPUT_COUNT;
}

void onEvent(Event e) {
  if (Remote::active() && (e == Event::OkShort || e == Event::OkLong)) {
    Remote::stopByUser();
    return;
  }
  if (e == Event::OkLong && !g_editing) {
    g_hold = !g_hold;
    Adc::freeze(g_hold);
    return;
  }
  const int dir = e == Event::Up ? -1 : e == Event::Down ? +1 : 0;
  switch (g_screen) {
    case Screen::Main:
      if (dir) stepChannel(dir);
      if (e == Event::OkShort) openMenu();
      break;
    case Screen::Menu: onMenu(e); break;
    case Screen::Partner: onPartner(e); break;
    case Screen::Notice:
      if (e == Event::OkShort) openMenu();
      break;
    case Screen::Full:
      if (dir && Meter::channel(g_channel).view == View::Scope) stepTimebase(dir);
      else if (dir) stepChannel(dir);
      if (e == Event::OkShort) {
        Meter::save(g_channel);  // the time base may have changed
        openMenu();
      }
      break;
  }
}

void runRemote(const char* line) {
  if (g_hold) {
    g_hold = false;
    Adc::freeze(false);
  }
  const bool before = Remote::active();
  Remote::execute(line);
  if (before != Remote::active()) {  // no menu may stay open over a session
    g_screen = Screen::Main;
    g_editing = false;
  }
}

// Serial 'v': "@@V <gpio> <volts> <pin mV> <raw> <OK|LOW|HIGH> <pulses>" per channel, then
// "@@END <last raster us> <last transfer us> <missed> <overruns>".
void printValues() {
  static const char* const kState[] = {"OK", "LOW", "HIGH"};
  for (int i = 0; i < Pins::INPUT_COUNT; ++i) {
    const Adc::Reading& r = Adc::reading(i);
    Serial.printf("@@V %d %.4f %.1f %.1f %s %lu\n", Pins::INPUTS[i].gpio,
                  Meter::channel(i).volts, r.mv, r.raw, kState[(int)r.state],
                  (unsigned long)Adc::pulses(i));
  }
  Serial.printf("@@END %lu %lu %lu %lu\n", (unsigned long)Board::display().lastRasterMicros(),
                (unsigned long)Board::display().lastTransferMicros(),
                (unsigned long)Adc::missed(), (unsigned long)Adc::overruns());
}

}  // namespace

void run() {
  static std::uint32_t drawnAt = 0;
  static bool dirty = true;

  // Editing needs live values to calibrate against, even while on hold.
  if (Adc::update() && (!g_hold || g_editing)) Meter::update();
  for (Event e = Buttons::poll(); e != Event::None; e = Buttons::poll()) {
    onEvent(e);
    dirty = true;
  }
  if (DebugSerial::valuesRequested()) printValues();
  if (const char* line = DebugSerial::line()) {
    runRemote(line);
    DebugSerial::lineDone();
  }
  Remote::poll();
  const std::uint32_t interval = Remote::active()           ? kRemoteRedrawMs
                                 : g_screen == Screen::Full ? kFullRedrawMs
                                                            : kRedrawMs;
  if (dirty || millis() - drawnAt >= interval) {
    drawnAt = millis();
    dirty = false;
    switch (g_screen) {
      case Screen::Main: drawMain(); break;
      case Screen::Menu: drawMenu(); break;
      case Screen::Full: drawFull(); break;
      case Screen::Partner: drawPartner(); break;
      case Screen::Notice: drawNotice(); break;
    }
    g_quietSince = micros();
  }
  delay(1);
}

}  // namespace App
