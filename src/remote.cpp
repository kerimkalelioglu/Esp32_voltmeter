#include "remote.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "adc.h"
#include "buttons.h"
#include "meter.h"
#include "pins.h"
#include "version.h"
#include "wave.h"

namespace Remote {
namespace {

using Output::Signal;

constexpr int kN = Pins::INPUT_COUNT;
constexpr int kReadMs = 50, kMinReadMs = 10, kMaxReadMs = 700;
constexpr int kMaxFastReadMs = 150;  // ring buffer of CH1
constexpr int kMaxWaitMs = 5000, kMaxLineMs = 10000;
constexpr int kMaxWaveSamples = 1000, kMaxWaveTotal = 2000;
constexpr int kTimeoutS = 120, kMinTimeoutS = 5, kMaxTimeoutS = 3600;
constexpr int kMinSwing = 150;  // raw counts; below this the levels are noise

struct Drive {
  int channel;
  Signal signal;
  int hz, duty;
};

struct Step {
  enum Kind { Id, Start, Stop, Set, Read, Wait, Wave, Timeout } kind;
  int value = 0;                // ms, samples or seconds
  std::vector<Drive> drives;    // Set
  std::vector<int> channels;    // Wave
};

bool g_active = false;
bool g_stoppedByUser = false;  // until START
const char* g_ended = "none";  // why the last session ended
std::uint32_t g_lastCommand = 0;
std::uint32_t g_timeoutMs = kTimeoutS * 1000;
Drive g_drives[kN];

// --- Session ----------------------------------------------------------------

void apply(const Drive& d) {
  g_drives[d.channel] = d;
  Meter::Channel& c = Meter::channel(d.channel);
  c.view = d.signal == Signal::Off ? Meter::View::Digital : Meter::View::Output;
  c.signal = d.signal;
  c.hz = d.hz;
  c.duty = d.duty;
  Meter::applyOutput(d.channel);
}

void begin() {
  g_stoppedByUser = false;
  if (g_active) return;
  Meter::releaseAll();
  for (int i = 0; i < kN; ++i) g_drives[i] = {i, Signal::Off, 1000, 50};
  g_active = true;
}

void end(const char* reason) {
  if (!g_active) return;
  g_active = false;
  g_ended = reason;
  g_timeoutMs = kTimeoutS * 1000;
  Meter::releaseAll();
  Meter::reload();
}

// --- Parser -----------------------------------------------------------------

std::vector<String> split(const String& text, char separator) {
  std::vector<String> parts;
  int from = 0;
  for (int i = 0; i <= (int)text.length(); ++i) {
    if (i < (int)text.length() && text[i] != separator) continue;
    String part = text.substring(from, i);
    part.trim();
    if (!part.isEmpty()) parts.push_back(part);
    from = i + 1;
  }
  return parts;
}

bool number(const String& text, int lo, int hi, int& out) {
  char* end = nullptr;
  const long v = strtol(text.c_str(), &end, 10);
  if (text.isEmpty() || *end || v < lo || v > hi) return false;
  out = (int)v;
  return true;
}

// "2=PWM,1000,25"; channel "ALL" is allowed for IN. Returns an error or "".
String parseDrive(const String& item, std::vector<Drive>& out) {
  const int eq = item.indexOf('=');
  if (eq < 1) return "expected <channel>=<mode>, got " + item;
  const String name = item.substring(0, eq);
  const std::vector<String> args = split(item.substring(eq + 1), ',');
  if (args.empty()) return "missing mode in " + item;
  const String& mode = args[0];
  Drive d{0, Signal::Off, 1000, 50};
  std::size_t count = 1;
  if (mode == "IN") d.signal = Signal::Off;
  else if (mode == "LOW") d.signal = Signal::Low;
  else if (mode == "HIGH") d.signal = Signal::High;
  else if (mode == "SQUARE") { d.signal = Signal::Square; count = 2; }
  else if (mode == "PWM") { d.signal = Signal::Pwm; count = 3; }
  else return "unknown mode " + mode + " (IN, LOW, HIGH, SQUARE,<hz>, PWM,<hz>,<duty>)";
  if (args.size() != count) return "wrong number of values in " + item;
  if (count > 1 && !number(args[1], Output::kMinHz, Output::kMaxHz, d.hz))
    return "frequency must be 1-20000 Hz";
  if (count > 2 && !number(args[2], Output::kMinDuty, Output::kMaxDuty, d.duty))
    return "duty must be 1-99 %";
  if (name == "ALL") {
    if (d.signal != Signal::Off) return "ALL works only with IN";
    for (int i = 0; i < kN; ++i) out.push_back({i, Signal::Off, 1000, 50});
    return "";
  }
  int channel = 0;
  if (!number(name, 1, kN, channel)) return "channel must be 1-6 or ALL, got " + name;
  d.channel = channel - 1;
  if (d.signal != Signal::Off && !Meter::canDrive(d.channel))
    return "channel " + name + " is input only";
  out.push_back(d);
  return "";
}

// "READ 100" -> step. Returns an error or "".
String parseStep(const String& text, Step& step) {
  String spaced = text;
  spaced.replace('\t', ' ');
  const std::vector<String> words = split(spaced, ' ');
  const String& verb = words[0];
  const std::size_t args = words.size() - 1;
  if (verb == "SET") {
    step.kind = Step::Set;
    if (args == 0) return "SET needs <channel>=<mode>";
    for (std::size_t i = 1; i < words.size(); ++i) {
      const String error = parseDrive(words[i], step.drives);
      if (!error.isEmpty()) return error;
    }
    return "";
  }
  if (verb == "WAVE") {
    step.kind = Step::Wave;
    if (args != 2 || !number(words[2], 2, kMaxWaveSamples, step.value))
      return "expected WAVE <channel,channel..> <samples 2-1000>";
    for (const String& name : split(words[1], ',')) {
      int channel = 0;
      if (!number(name, 1, kN, channel)) return "channel must be 1-6, got " + name;
      step.channels.push_back(channel - 1);
    }
    if (step.channels.empty() || (int)step.channels.size() * step.value > kMaxWaveTotal)
      return "WAVE: at most 2000 samples in total";
    return "";
  }
  if (args > 1) return "too many values for " + verb;
  const String value = args ? words[1] : String();
  if (verb == "READ") {
    step.kind = Step::Read;
    step.value = kReadMs;
    if (args && !number(value, kMinReadMs, kMaxReadMs, step.value)) return "READ: 10-700 ms";
    return "";
  }
  if (verb == "WAIT") {
    step.kind = Step::Wait;
    return number(value, 0, kMaxWaitMs, step.value) ? "" : "WAIT: 0-5000 ms";
  }
  if (verb == "TIMEOUT") {
    step.kind = Step::Timeout;
    return number(value, kMinTimeoutS, kMaxTimeoutS, step.value) ? "" : "TIMEOUT: 5-3600 s";
  }
  if (args) return verb + " takes no value";
  if (verb == "ID") step.kind = Step::Id;
  else if (verb == "START") step.kind = Step::Start;
  else if (verb == "STOP") step.kind = Step::Stop;
  else return "unknown command " + verb + " (ID, START, STOP, SET, READ, WAIT, WAVE, TIMEOUT)";
  return "";
}

// --- Measuring --------------------------------------------------------------

const char* modeName(Signal s) {
  static const char* const kNames[] = {"IN", "LOW", "HIGH", "SQUARE", "PWM"};
  return kNames[(int)s];
}

// The display does not draw meanwhile, so the samples are undisturbed.
// False: OK was pressed.
bool pause(int ms) {
  const std::uint32_t start = millis();
  do {
    const Buttons::Event e = Buttons::poll();
    if (e == Buttons::Event::OkShort || e == Buttons::Event::OkLong) return false;
    delay(1);
  } while (millis() - start < (std::uint32_t)ms);
  return true;
}

std::uint16_t* samples() {
  static std::uint16_t* buffer = new std::uint16_t[Adc::ringSize(0)];
  return buffer;
}

void appendf(String& out, const char* format, ...) __attribute__((format(printf, 2, 3)));
void appendf(String& out, const char* format, ...) {
  char buffer[96];
  va_list args;
  va_start(args, format);
  vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  out += buffer;
}

void appendChannel(String& out, int i, int ms) {
  const Meter::Channel& c = Meter::channel(i);
  const bool driven = c.view == Meter::View::Output && c.signal != Signal::Off;
  appendf(out, "{\"n\":%d,\"mode\":\"%s\"", i + 1, driven ? modeName(c.signal) : "IN");
  if (driven) {  // the ADC sees the pin, not the terminal behind the resistor
    if (c.signal == Signal::Square || c.signal == Signal::Pwm)
      appendf(out, ",\"hz\":%d,\"duty\":%d", c.hz, c.signal == Signal::Pwm ? c.duty : 50);
    out += "}";
    return;
  }
  if (i == 0) ms = std::min(ms, kMaxFastReadMs);
  std::uint16_t* s = samples();
  const int n = Adc::capture(i, s, std::max(2, (int)(ms * Adc::rate(i) / 1000)));
  const Wave::Stats st = Wave::analyse(s, n, Adc::rate(i));
  const float middle = (st.lo + st.hi) / 2.0f;
  std::uint32_t sum = 0;
  int high = 0;
  for (int k = 0; k < n; ++k) {
    sum += s[k];
    high += s[k] > middle;
  }
  const float raw = n ? (float)sum / n : 0;
  appendf(out, ",\"v\":%.3f,\"min\":%.2f,\"max\":%.2f", Meter::rawToVolts(i, raw),
          Meter::rawToVolts(i, st.lo), Meter::rawToVolts(i, st.hi));
  if (st.lo <= 1) out += ",\"below_range\":true";
  if (st.hi >= 4090) out += ",\"above_range\":true";
  if (st.hi - st.lo >= kMinSwing) {
    // Share of the time above the middle; right even when the signal is
    // faster than the sampling.
    appendf(out, ",\"duty\":%.1f", 100.0f * high / n);
    if (st.periodic) appendf(out, ",\"%s\":%.1f", i == 0 ? "hz" : "hz_maybe_alias", st.hz);
  }
  out += "}";
}

void appendWave(String& out, const Step& step) {
  bool first = true;
  for (const int i : step.channels) {
    const Meter::Channel& c = Meter::channel(i);
    const bool driven = c.view == Meter::View::Output && c.signal != Signal::Off;
    std::uint16_t* s = samples();
    const int n = driven ? 0 : Adc::capture(i, s, step.value);  // see appendChannel()
    appendf(out, "%s{\"n\":%d,\"rate\":%.0f,\"v\":[", first ? "" : ",", i + 1, Adc::rate(i));
    first = false;
    for (int k = 0; k < n; ++k) appendf(out, "%s%.2f", k ? "," : "", Meter::rawToVolts(i, s[k]));
    out += "]}";
  }
}

void appendId(String& out) {
  out += ",\"device\":\"esp32_voltmeter\",\"fw\":\"" FW_VERSION_STRING "\",\"channels\":[";
  for (int i = 0; i < kN; ++i)
    appendf(out, "%s{\"n\":%d,\"pin\":\"%s\",\"output\":%s,\"rate\":%.0f,\"max_v\":%.1f}",
            i ? "," : "", i + 1, Pins::INPUTS[i].where, Meter::canDrive(i) ? "true" : "false",
            Adc::rate(i), Meter::toVolts(i, 3000.0f));
  out += "]";
}

String quoted(const String& text) {
  String out = "\"";
  for (const char c : text) {
    if (c == '"' || c == '\\') out += '\\';
    out += c >= ' ' && c < 127 ? c : '?';
  }
  return out + "\"";
}

// Runs the steps; `body` gets the fields of the answer. Returns an error or "".
String runSteps(const std::vector<Step>& steps, String& body) {
  String reads, waves;
  String error;
  const std::uint32_t start = millis();
  for (const Step& step : steps) {
    bool goOn = true;
    switch (step.kind) {
      case Step::Id: appendId(body); break;
      case Step::Start: begin(); break;
      case Step::Stop: end("stopped by command"); break;
      case Step::Timeout: g_timeoutMs = step.value * 1000; break;
      case Step::Set:
        if (g_stoppedByUser) {
          error = "the user pressed OK on the device to stop; ask before you send START";
          break;
        }
        begin();
        for (const Drive& d : step.drives) apply(d);
        goOn = pause(2);
        break;
      case Step::Wait: goOn = pause(step.value); break;
      case Step::Read:
        goOn = pause(step.value);
        if (!goOn) break;
        appendf(reads, "%s{\"t_ms\":%lu,\"ch\":[", reads.isEmpty() ? "" : ",",
                (unsigned long)(millis() - start));
        for (int i = 0; i < kN; ++i) {
          if (i) reads += ",";
          appendChannel(reads, i, step.value);
        }
        reads += "]}";
        break;
      case Step::Wave: {
        float seconds = 0;
        for (const int i : step.channels)
          seconds = std::max(seconds, step.value / Adc::rate(i));
        goOn = pause((int)(seconds * 1000) + 2);
        if (!goOn) break;
        if (!waves.isEmpty()) waves += ",";
        appendWave(waves, step);
        break;
      }
    }
    if (!goOn) {
      stopByUser();
      error = "the user pressed OK on the device to stop";
    }
    if (!error.isEmpty()) break;
  }
  if (!reads.isEmpty()) body += ",\"reads\":[" + reads + "]";
  if (!waves.isEmpty()) body += ",\"waves\":[" + waves + "]";
  return error;
}

}  // namespace

void execute(const char* line) {
  String text = line;
  text.toUpperCase();
  text.trim();
  // "#17 READ": the number comes back in the answer.
  long id = -1;
  if (text.startsWith("#")) {
    id = text.substring(1).toInt();
    const int space = text.indexOf(' ');
    text = space < 0 ? String() : text.substring(space + 1);
  }

  // The whole line is checked before anything is done.
  std::vector<Step> steps;
  String error;
  int total = 0;
  for (const String& part : split(text, ';')) {
    Step step{};
    error = parseStep(part, step);
    if (!error.isEmpty()) break;
    if (step.kind == Step::Wait || step.kind == Step::Read) total += step.value;
    if (step.kind == Step::Wave) total += step.value * 1000 / kMaxWaveSamples / 2;
    steps.push_back(step);
  }
  if (error.isEmpty() && steps.empty()) error = "empty command";
  if (error.isEmpty() && total > kMaxLineMs) error = "one line may take at most 10 s";

  String body;
  if (error.isEmpty()) error = runSteps(steps, body);
  g_lastCommand = millis();

  String out = "{";
  if (id >= 0) appendf(out, "\"id\":%ld,", id);
  out += error.isEmpty() ? "\"ok\":true" : "\"ok\":false,\"error\":" + quoted(error);
  appendf(out, ",\"up_ms\":%lu,\"session\":%s", (unsigned long)millis(), g_active ? "true" : "false");
  if (!g_active) appendf(out, ",\"last_session\":\"%s\"", g_ended);
  if (Adc::simulated()) out += ",\"simulated\":true";  // not real values
  out += body;
  out += "}";
  Serial.println(out);
}

void poll() {
  if (g_active && millis() - g_lastCommand > g_timeoutMs) end("timeout");
}

bool active() { return g_active; }

void stopByUser() {
  g_stoppedByUser = true;
  end("stopped on the device");
}

}  // namespace Remote
