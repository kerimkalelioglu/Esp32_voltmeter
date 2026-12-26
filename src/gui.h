#pragma once
// Screens. Every screen keeps the three soft keys on the right edge, aligned
// with the physical UP / OK / DOWN buttons; only their labels change.

#include <cstdint>

namespace Gui {

enum class Tone : std::uint8_t { Normal, Muted, Good, Warn, Bad, Accent };

struct Row {
  const char* label = nullptr;
  const char* value = nullptr;
  Tone tone = Tone::Normal;  // colour of the value (label too for Bad/Warn rows)
  int color = -1;            // palette index for the value, overrides tone
};

struct Keys {
  const char* up = "UP";
  const char* ok = "OK";
  const char* down = "DOWN";
  bool okPrimary = true;
  bool okDanger = false;
};

struct ListView {
  const char* title = "";
  const char* subtitle = "";
  const char* badge = nullptr;
  Tone badgeTone = Tone::Muted;
  const Row* rows = nullptr;
  int count = 0;
  int selected = 0;
  int top = 0;
  bool editing = false;  // highlights the selected value
  Keys keys;
};

constexpr int kVisibleRows = 6;

void list(const ListView& view);

// Up to three lines in `detail`, separated by '\n'.
void message(const char* title, const char* detail, Tone tone, const Keys& keys);

// Text entry, one character at a time: `chars` is the set to choose from, the one
// at `selected` is in the middle. Shows the end of `entered`.
void picker(const char* title, const char* entered, const char* chars, int selected,
            const Keys& keys);

// Channel colours the user can choose from.
constexpr int kColors = 8;
const char* colorName(int index);

enum class Style : std::uint8_t { Digital, Analog, Scope, Probe, Continuity, Diode, Output };
enum class Logic : std::uint8_t { Low, Mid, High };

// Everything a channel can show; each style uses its own part.
struct ChannelView {
  Style style = Style::Digital;
  int color = 0;
  const char* value = "";     // digits only
  const char* tag = nullptr;  // LOW / OVER / SIM
  bool over = false;
  float volts = 0;
  float fullScale = 1;        // scale end in volts, the scale starts at 0
  int majors = 5;             // even divisions of the scale
  const char* scaleTop = "";     // ends of the scale (scope: of the visible range)
  const char* scaleBottom = "";
  const char* minText = "";
  const char* maxText = "";
  // Scope: trace per pixel column, 0..1 of the plot height
  const float* lo = nullptr;
  const float* hi = nullptr;
  int columns = 0;
  bool triggered = false;
  int divY = 8;                  // horizontal grid divisions on the full screen
  const char* timeDiv = "";
  const char* voltDiv = "";
  const char* vpp = "";
  // Scope and probe
  const char* freq = "";
  const char* duty = "";
  // Probe
  Logic logic = Logic::Low;
  bool pulsing = false;
  const char* pulses = "";
  // Continuity and diode test; both channels of a pair show the same
  const char* pairText = "";  // e.g. "CH2+  CH4-"
  const char* state = "";     // OPEN / CLOSED, or OL
  const char* ohms = "";
  bool open = true;
  bool closed = false;
  bool zeroed = false;
  // Output (state: OFF / LOW / HIGH / SQUARE / PWM, with freq and duty)
  bool active = false;    // the pin is driven
  bool waveform = false;  // square or PWM
  float dutyFraction = 0.5f;
};

constexpr int kCards = 6;
constexpr int kCardPlotW = 88, kCardDivX = 4;    // scope plot in a card
constexpr int kFullPlotW = 300, kFullDivX = 10;  // scope plot on the full screen

// Main screen: 3 x 2 cards, and three marks beside the UP / OK / DOWN buttons.
// The OK mark turns yellow on hold.
void meter(const ChannelView (&cards)[kCards], int selected, bool hold);

// One channel on the whole screen.
void full(int channel, const ChannelView& view, bool hold);

}  // namespace Gui
