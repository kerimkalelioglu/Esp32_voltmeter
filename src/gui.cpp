#include "gui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "StencilGfx.h"
#include "board.h"

namespace Gui {
namespace {

using stencil::gfx::A4Font;
using stencil::gfx::DrawingContext;
using stencil::gfx::LineCap;
using stencil::gfx::LineJoin;
using stencil::gfx::Rgba;
using stencil::gfx::Surface;
using stencil::gfx::VectorPoint;
using stencil::gfx::VectorRect;
using stencil::gfx::assets::kInterBody12;
using stencil::gfx::assets::kInterCaption10;
using stencil::gfx::assets::kInterLabel11;
using stencil::gfx::assets::kInterTitle16;
using stencil::gfx::assets::kInterHuge80;
using stencil::gfx::assets::kInterValue32;

constexpr int kW = 320;
constexpr int kH = 240;
constexpr int kHeader = 36;
constexpr double kRailX = 293.0;                   // soft key centre
constexpr double kKeyY[] = {41.0, 120.0, 199.0};   // UP, OK, DOWN
constexpr double kContentW = 258.0;                // left of the key rail
constexpr VectorRect kScreen{0, 0, kW, kH};

// Stable ILI9341 primaries (cheap panels render subtle shades badly).
const Rgba cBlack = Rgba::fromBytes(0, 0, 0);
const Rgba cNavy = Rgba::fromBytes(0, 0, 123);
const Rgba cGrey = Rgba::fromBytes(123, 125, 123);
const Rgba cLight = Rgba::fromBytes(198, 195, 198);
const Rgba cWhite = Rgba::fromBytes(255, 255, 255);
const Rgba cGreen = Rgba::fromBytes(0, 255, 0);
const Rgba cDarkGreen = Rgba::fromBytes(0, 125, 0);
const Rgba cYellow = Rgba::fromBytes(255, 255, 0);
const Rgba cRed = Rgba::fromBytes(255, 0, 0);
const Rgba cCyan = Rgba::fromBytes(0, 255, 255);

Rgba alpha(Rgba color, double value) {
  color.alpha = std::clamp(value, 0.0, 1.0);
  return color;
}

const Rgba cMark = Rgba::fromBytes(34, 177, 76);
const Rgba cFrame = Rgba::fromBytes(195, 195, 195);

struct Color {
  const char* name;
  std::uint8_t r, g, b;
};
constexpr Color kPalette[kColors] = {
    {"YELLOW", 255, 255, 0}, {"CYAN", 0, 255, 255},   {"MAGENTA", 255, 60, 255},
    {"GREEN", 0, 255, 0},    {"ORANGE", 255, 150, 0}, {"BLUE", 90, 150, 255},
    {"WHITE", 255, 255, 255}, {"RED", 255, 40, 40},
};
Rgba palette(int i) { return Rgba::fromBytes(kPalette[i].r, kPalette[i].g, kPalette[i].b); }

Rgba toneColor(Tone tone) {
  switch (tone) {
    case Tone::Muted: return cLight;
    case Tone::Good: return cGreen;
    case Tone::Warn: return cYellow;
    case Tone::Bad: return cRed;
    case Tone::Accent: return cCyan;
    default: return cWhite;
  }
}

void fill(DrawingContext& g, VectorRect r, double radius, Rgba color) {
  g.setSource(color);
  if (radius > 0) g.roundedRectangle(r, radius, radius);
  else g.rectangle(r);
  g.fill();
}

void stroke(DrawingContext& g, VectorRect r, double radius, Rgba color, double w = 1.0) {
  g.setSource(color);
  g.setLineWidth(w);
  g.setLineJoin(LineJoin::Round);
  if (radius > 0) g.roundedRectangle(r, radius, radius);
  else g.rectangle(r);
  g.stroke();
}

void line(DrawingContext& g, VectorPoint a, VectorPoint b, Rgba color, double w = 1.0) {
  g.setSource(color);
  g.setLineWidth(w);
  g.setLineCap(LineCap::Round);
  g.moveTo(a.x, a.y);
  g.lineTo(b.x, b.y);
  g.stroke();
}

int textWidth(const A4Font& font, const char* s) {
  return s ? stencil::gfx::measureText(font, s).width : 0;
}

void text(Surface& s, const A4Font& font, double x, double y, const char* value,
          Rgba color) {
  stencil::gfx::drawTextA4(s, font, {x, y}, value ? value : "", color, kScreen);
}

// Draws text, shortening it with "..." when it does not fit maxWidth.
void fitted(Surface& s, const A4Font& font, double x, double y, int maxWidth,
            const char* value, Rgba color) {
  if (!value || maxWidth <= 0) return;
  if (textWidth(font, value) <= maxWidth) {
    text(s, font, x, y, value, color);
    return;
  }
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%s", value);
  std::size_t n = std::strlen(buffer);
  while (n > 3 && textWidth(font, buffer) > maxWidth) buffer[--n] = '\0';
  if (n >= 3) std::memcpy(buffer + n - 3, "...", 3);
  text(s, font, x, y, buffer, color);
}

void appBar(Surface& s, DrawingContext& g, const char* title, const char* subtitle,
            const char* badge, Tone badgeTone) {
  line(g, {0, kHeader - 0.5}, {kW, kHeader - 0.5}, alpha(cGrey, 0.7));
  const bool sub = subtitle && *subtitle;
  fitted(s, kInterBody12, 10, sub ? 3 : 10, 170, title, cWhite);
  if (sub) fitted(s, kInterCaption10, 10, 20, 170, subtitle, cLight);
  if (badge && *badge) {
    const Rgba color = toneColor(badgeTone);
    const int w = std::clamp(textWidth(kInterCaption10, badge) + 24, 50, 92);
    const double left = 266.0 - w;
    fill(g, {left, 8, (double)w, 20}, 10, cNavy);
    g.setSource(color);
    g.circle({left + 10, 18}, 3.0);
    g.fill();
    fitted(s, kInterCaption10, left + 17, 13, w - 21, badge, color);
  }
}

void softKeys(Surface& s, DrawingContext& g, const Keys& keys) {
  const char* labels[3] = {keys.up, keys.ok, keys.down};
  for (int i = 0; i < 3; ++i) {
    const char* label = labels[i];
    if (!label || !*label) continue;
    constexpr double w = 46, h = 58;
    const VectorRect r{kRailX - w / 2, kKeyY[i] - h / 2, w, h};
    Rgba bg = cNavy, fg = cWhite;
    if (i == 1 && keys.okDanger) {
      bg = cRed;
    } else if (i == 1 && keys.okPrimary) {
      bg = cGreen;
      fg = cBlack;
    }
    fill(g, r, 12, bg);
    stroke(g, r, 12, alpha(cGrey, 0.8), 0.8);
    const int tw = textWidth(kInterCaption10, label);
    fitted(s, kInterCaption10, kRailX - std::min<double>(tw, w - 6) / 2, kKeyY[i] - 6,
           (int)w - 6, label, fg);
  }
}

// The display clears the frame to black before painting.
template <typename Painter>
void render(Painter&& painter) {
  Board::display().render([&](Surface& surface) {
    DrawingContext g(surface);
    painter(surface, g);
  });
}

}  // namespace

void list(const ListView& v) {
  render([&](Surface& s, DrawingContext& g) {
    appBar(s, g, v.title, v.subtitle, v.badge, v.badgeTone);
    constexpr double rowH = 32.0, top = 40.0;
    for (int r = 0; r < kVisibleRows; ++r) {
      const int index = v.top + r;
      if (index < 0 || index >= v.count) break;
      const Row& row = v.rows[index];
      const bool sel = index == v.selected;
      const double y = top + r * rowH;
      fill(g, {6, y, kContentW, rowH - 4}, 7, sel ? (v.editing ? cDarkGreen : cNavy) : cBlack);
      if (sel) fill(g, {6, y + 5, 3, rowH - 14}, 1.5, v.editing ? cYellow : cGreen);
      const Rgba labelColor = (row.tone == Tone::Bad || row.tone == Tone::Warn)
                                  ? toneColor(row.tone)
                                  : cWhite;
      const int valueW = row.value ? textWidth(kInterLabel11, row.value) : 0;
      const int labelMax = row.value ? (int)kContentW - 24 - std::min(valueW, 130) : (int)kContentW - 20;
      fitted(s, kInterBody12, 15, y + 7, labelMax, row.label, labelColor);
      if (row.value) {
        const Rgba vc = row.color >= 0          ? palette(row.color)
                        : sel && v.editing ? cYellow
                                           : toneColor(row.tone);
        const int w = std::min(valueW, 130);
        fitted(s, kInterLabel11, 6 + kContentW - 8 - w, y + 8, 130, row.value, vc);
      }
    }
    // Scroll indicator when the list is longer than the screen.
    if (v.count > kVisibleRows) {
      const double trackTop = 42, trackH = kVisibleRows * rowH - 8;
      const double thumbH = std::max(14.0, trackH * kVisibleRows / v.count);
      const double thumbY =
          trackTop + (trackH - thumbH) * v.top / std::max(1, v.count - kVisibleRows);
      fill(g, {266, trackTop, 2, trackH}, 1, alpha(cGrey, 0.6));
      fill(g, {265, thumbY, 4, thumbH}, 2, cLight);
    }
    softKeys(s, g, v.keys);
  });
}

void message(const char* title, const char* detail, Tone tone, const Keys& keys) {
  render([&](Surface& s, DrawingContext& g) {
    const Rgba accent = toneColor(tone);
    fill(g, {8, 24, kContentW, 190}, 16, cNavy);
    fill(g, {8, 24, 6, 190}, 3, accent);
    fitted(s, kInterTitle16, 26, 44, (int)kContentW - 30, title, accent);
    char buffer[160];
    std::snprintf(buffer, sizeof(buffer), "%s", detail ? detail : "");
    double y = 92;
    char* save = nullptr;
    for (char* part = strtok_r(buffer, "\n", &save); part && y < 200;
         part = strtok_r(nullptr, "\n", &save)) {
      fitted(s, kInterBody12, 26, y, (int)kContentW - 30, part, cWhite);
      y += 26;
    }
    softKeys(s, g, keys);
  });
}

void picker(const char* title, const char* entered, const char* chars, int selected,
            const Keys& keys) {
  render([&](Surface& s, DrawingContext& g) {
    fitted(s, kInterBody12, 10, 10, (int)kContentW - 10, title, cLight);
    stroke(g, {8, 36, kContentW - 4, 32}, 6, cGrey, 1);
    while (*entered && textWidth(kInterTitle16, entered) > kContentW - 34) ++entered;
    text(s, kInterTitle16, 16, 42, entered, cWhite);
    fill(g, {18.0 + textWidth(kInterTitle16, entered), 43, 2, 18}, 0, cGreen);

    const int count = (int)std::strlen(chars);
    constexpr double centre = 135, cell = 44, y = 108;
    fill(g, {centre - 23, y - 8, 46, 58}, 10, cNavy);
    for (int k = -2; k <= 2; ++k) {
      const char one[2] = {chars[((selected + k) % count + count) % count], 0};
      const A4Font& font = k == 0 ? kInterValue32 : kInterTitle16;
      text(s, font, centre + k * cell - textWidth(font, one) / 2, k == 0 ? y : y + 11, one,
           k == 0 ? cGreen : cLight);
    }
    text(s, kInterCaption10, 10, 190, "OK: ADD THE CHARACTER", cLight);
    text(s, kInterCaption10, 10, 208, "HOLD OK: BACK TO THE LIST", cLight);
    softKeys(s, g, keys);
  });
}

namespace {

// Centred number with equally wide digits, so it does not jump while changing.
void number(Surface& s, const A4Font& font, double cx, double y, const char* value,
            Rgba color) {
  const int cell = textWidth(font, "0");
  const auto advance = [&](char c) {
    const char one[2] = {c, 0};
    return c >= '0' && c <= '9' ? cell : textWidth(font, one);
  };
  int width = 0;
  for (const char* p = value; *p; ++p) width += advance(*p);
  double x = cx - width / 2;
  for (const char* p = value; *p; ++p) {
    const char one[2] = {*p, 0};
    text(s, font, x + (advance(*p) - textWidth(font, one)) / 2, y, one, color);
    x += advance(*p);
  }
}

void right(Surface& s, const A4Font& font, double x, double y, const char* value, Rgba color) {
  text(s, font, x - textWidth(font, value), y, value, color);
}

void centred(Surface& s, const A4Font& font, double cx, double y, const char* value,
             Rgba color) {
  text(s, font, cx - textWidth(font, value) / 2, y, value, color);
}

// Opaque vertical line; far quicker than a path for traces and grids.
void column(Surface& s, int x, int y0, int y1, Rgba color, int step = 1) {
  x -= s.originX();
  if (x < 0 || x >= s.width()) return;
  const std::uint32_t argb = 0xff000000u | (std::uint32_t)(color.red * 255) << 16 |
                             (std::uint32_t)(color.green * 255) << 8 |
                             (std::uint32_t)(color.blue * 255);
  std::uint32_t* p = s.pixels() + x;
  const int stride = s.strideBytes() / 4;
  for (int y = y0; y <= y1; y += step) {
    const int row = y - s.originY();
    if (row >= 0 && row < s.height()) p[row * stride] = argb;
  }
}

void marks(DrawingContext& g, bool hold) {
  for (int i = 0; i < 3; ++i)
    fill(g, {311, 4 + i * 81.5, 7, 65}, 3, i == 1 && hold ? cYellow : cMark);
}

void bar(DrawingContext& g, VectorRect r, const ChannelView& v) {
  const double level = std::clamp<double>(v.volts / v.fullScale, 0.0, 1.0);
  fill(g, r, r.height / 2, alpha(cGrey, 0.5));
  if (level * r.width >= r.height)
    fill(g, {r.x, r.y, r.width * level, r.height}, r.height / 2, v.over ? cRed : palette(v.color));
}

void plot(Surface& s, const ChannelView& v, int x, int y, int w, int h, int divX, int divY) {
  const Rgba grid = Rgba::fromBytes(90, 90, 90);
  for (int i = 0; i <= divX; ++i) column(s, x + std::min(i * w / divX, w - 1), y, y + h - 1, grid, 3);
  for (int i = 0; i <= divY; ++i)
    for (int px = 0; px < w; px += 3)
      column(s, x + px, y + std::min(i * h / divY, h - 1), y + std::min(i * h / divY, h - 1), grid);
  const Rgba color = palette(v.color);
  for (int c = 0; c < v.columns && c < w; ++c) {
    const auto toY = [&](float f) {
      return y + (int)std::lround((1.0f - std::clamp(f, 0.0f, 1.0f)) * (h - 2));
    };
    column(s, x + c, toY(v.hi[c]), toY(v.lo[c]) + 1, color);
  }
}

// The two ends of the scale, left and right.
void scaleEnds(Surface& s, double leftX, double rightX, double y, const ChannelView& v) {
  text(s, kInterCaption10, leftX, y, v.scaleBottom, cLight);
  right(s, kInterCaption10, rightX, y, v.scaleTop, cLight);
}

// Moving-coil style scale with the needle turning around `pivot`.
void gauge(Surface& s, DrawingContext& g, const ChannelView& v, VectorPoint pivot, double radius,
           double sweep, bool large) {
  const auto at = [&](double fraction, double r) {
    const double a = (fraction * 2 - 1) * sweep;
    return VectorPoint{pivot.x + r * std::sin(a), pivot.y - r * std::cos(a)};
  };
  constexpr double kUp = -1.5707963267948966;
  g.setSource(cLight);
  g.setLineWidth(large ? 2 : 1.5);
  g.setLineCap(LineCap::Butt);
  g.arc(pivot, radius, kUp - sweep, kUp + sweep);
  g.stroke();
  const int minors = large ? v.majors * 5 : v.majors;
  for (int i = 0; i <= minors; ++i) {
    const bool major = !large || i % 5 == 0;
    const double f = (double)i / minors;
    line(g, at(f, radius), at(f, radius - (large ? (major ? 16 : 8) : 6)), cLight, major ? 2 : 1);
    if (large && major) {
      char label[16];
      std::snprintf(label, sizeof(label), "%g", v.fullScale * i / minors);
      const VectorPoint p = at(f, radius - 28);
      centred(s, kInterBody12, p.x, p.y - 7, label, cWhite);
    }
  }
  const double f = std::clamp<double>(v.volts / v.fullScale, -0.03, 1.03);
  const Rgba color = v.over ? cRed : palette(v.color);
  line(g, pivot, at(f, radius - 3), color, large ? 3 : 2);
  g.setSource(color);
  g.circle(pivot, large ? 8 : 4);
  g.fill();
}

const char* logicName(const ChannelView& v) {
  if (v.pulsing) return "PULSE";
  return v.logic == Logic::High ? "HIGH" : v.logic == Logic::Low ? "LOW" : "MID";
}

Rgba logicColor(const ChannelView& v) {
  if (v.pulsing) return cYellow;
  return v.logic == Logic::High ? cRed : v.logic == Logic::Low ? cGreen : cLight;
}

void volts(Surface& s, const A4Font& font, double rightX, double y, const ChannelView& v) {
  char buffer[24];
  std::snprintf(buffer, sizeof(buffer), "%s V", v.value);
  right(s, font, rightX, y, buffer, v.over ? cRed : cWhite);
}

// Three periods of the output signal, starting with the rising edge.
void pulses(DrawingContext& g, VectorRect r, double thick, const ChannelView& v) {
  const Rgba color = palette(v.color);
  const double period = r.width / 3;
  const double high = std::clamp(period * v.dutyFraction, thick, period - thick);
  for (int i = 0; i < 3; ++i) {
    const double x = r.x + i * period;
    fill(g, {x, r.y, thick, r.height}, 0, color);
    fill(g, {x, r.y, high, thick}, 0, color);
    fill(g, {x + high, r.y, thick, r.height}, 0, color);
    fill(g, {x + high, r.y + r.height - thick, period - high + thick, thick}, 0, color);
  }
}

void card(Surface& s, DrawingContext& g, int index, const ChannelView& v, double x, double y,
          double w) {
  const Rgba color = palette(v.color);
  char label[16];
  std::snprintf(label, sizeof(label), "CH%d", index + 1);
  text(s, kInterBody12, x + 10, y + 8, label, color);
  // The scope and the probe show the voltage in the corner; a tag replaces it.
  if (v.tag) right(s, kInterCaption10, x + w - 10, y + 10, v.tag, v.over ? cRed : cLight);
  else if (v.style == Style::Scope || v.style == Style::Probe)
    volts(s, kInterCaption10, x + w - 8, y + 10, v);
  if (v.style == Style::Continuity && v.closed) {
    fill(g, {x + 6, y + 27, w - 12, 60}, 10, cDarkGreen);
  }

  switch (v.style) {
    case Style::Digital:
      number(s, kInterValue32, x + w / 2, y + 30, v.value, v.over ? cRed : color);
      centred(s, kInterTitle16, x + w / 2, y + 70, "V", cLight);
      scaleEnds(s, x + 10, x + w - 10, y + 86, v);
      bar(g, {x + 10, y + 102, w - 20, 6}, v);
      break;
    case Style::Analog: {
      gauge(s, g, v, {x + w / 2, y + 84}, 53, 0.9, false);
      char value[24];
      scaleEnds(s, x + 8, x + w - 8, y + 72, v);
      std::snprintf(value, sizeof(value), "%s V", v.value);
      centred(s, kInterBody12, x + w / 2, y + 95, value, v.over ? cRed : cWhite);
      break;
    }
    case Style::Scope:
      plot(s, v, (int)x + 6, (int)y + 27, kCardPlotW, 57, kCardDivX, v.majors);
      text(s, kInterCaption10, x + 8, y + 28, v.scaleTop, cLight);
      text(s, kInterCaption10, x + 8, y + 71, v.scaleBottom, cLight);
      text(s, kInterCaption10, x + 9, y + 87, v.freq, cWhite);
      text(s, kInterCaption10, x + 9, y + 101, v.vpp, cLight);
      right(s, kInterCaption10, x + w - 8, y + 101, v.timeDiv, cLight);
      break;
    case Style::Probe:
      centred(s, v.pulsing ? kInterTitle16 : kInterValue32, x + w / 2, y + (v.pulsing ? 40 : 30),
              logicName(v), logicColor(v));
      centred(s, kInterBody12, x + w / 2, y + 74, v.freq, cWhite);
      centred(s, kInterCaption10, x + w / 2, y + 92, v.pulses, cWhite);
      scaleEnds(s, x + 10, x + w - 10, y + 92, v);
      bar(g, {x + 10, y + 107, w - 20, 5}, v);
      break;
    case Style::Continuity:
      centred(s, kInterTitle16, x + w / 2, y + 36, v.state, v.closed ? cWhite : color);
      centred(s, kInterBody12, x + w / 2, y + 64, v.ohms, cWhite);
      centred(s, kInterCaption10, x + w / 2, y + 98, v.pairText, cLight);
      break;
    case Style::Diode:
      if (v.open) centred(s, kInterValue32, x + w / 2, y + 30, v.state, color);
      else number(s, kInterValue32, x + w / 2, y + 30, v.value, color);
      centred(s, kInterTitle16, x + w / 2, y + 70, "V", cLight);
      centred(s, kInterCaption10, x + w / 2, y + 98, v.pairText, cLight);
      break;
    case Style::Output:
      if (!v.waveform) {
        centred(s, kInterValue32, x + w / 2, y + 40, v.state, v.active ? color : cLight);
        break;
      }
      pulses(g, {x + 12, y + 32, w - 26, 24}, 2, v);
      centred(s, kInterBody12, x + w / 2, y + 66, v.freq, cWhite);
      centred(s, kInterBody12, x + w / 2, y + 82, v.duty, cWhite);
      centred(s, kInterCaption10, x + w / 2, y + 100, v.state, cLight);
      break;
  }
}

void fullProbe(Surface& s, DrawingContext& g, const ChannelView& v) {
  const struct { const char* name; bool on; Rgba color; } leds[] = {
      {"HIGH", v.logic == Logic::High && !v.pulsing, cRed},
      {"PULSE", v.pulsing, cYellow},
      {"LOW", v.logic == Logic::Low && !v.pulsing, cGreen},
  };
  for (int i = 0; i < 3; ++i) {
    const double y = 62 + i * 48;
    g.setSource(leds[i].on ? leds[i].color : alpha(cGrey, 0.4));
    g.circle({32, y}, 15);
    g.fill();
    text(s, kInterTitle16, 58, y - 9, leds[i].name, leds[i].on ? cWhite : cGrey);
  }
  centred(s, kInterValue32, 216, 42, logicName(v), logicColor(v));
  const struct { const char* label; const char* value; } rows[] = {
      {"FREQ", v.freq}, {"DUTY", v.duty}, {"COUNT", v.pulses}};
  for (int i = 0; i < 3; ++i) {
    text(s, kInterBody12, 140, 100 + i * 26, rows[i].label, cLight);
    right(s, kInterTitle16, 298, 97 + i * 26, rows[i].value, cWhite);
  }
  bar(g, {10, 186, 288, 8}, v);
  scaleEnds(s, 10, 298, 197, v);
  text(s, kInterCaption10, 10, 217, "LOW < 0.8 V     HIGH > 2.0 V", cLight);
}

}  // namespace

const char* colorName(int index) { return kPalette[index].name; }

void meter(const ChannelView (&cards)[kCards], int selected, bool hold) {
  render([&](Surface& s, DrawingContext& g) {
    constexpr double w = 101, h = 119, gap = 2, left = 1, border = 2;
    for (int i = 0; i < kCards; ++i) {
      const double x = left + (i % 3) * (w + gap), y = (i / 3) * (h + gap);
      stroke(g, {x + border / 2, y + border / 2, w - border, h - border}, 14,
             i == selected ? cMark : cFrame, border);
      card(s, g, i, cards[i], x, y, w);
    }
    marks(g, hold);
  });
}

void full(int channel, const ChannelView& v, bool hold) {
  render([&](Surface& s, DrawingContext& g) {
    const Rgba color = palette(v.color);
    char label[16];
    std::snprintf(label, sizeof(label), "CH%d", channel + 1);
    text(s, kInterTitle16, 6, 2, label, color);
    if (v.tag) text(s, kInterCaption10, 48, 7, v.tag, v.over ? cRed : cLight);

    switch (v.style) {
      case Style::Digital:
        number(s, kInterHuge80, 154, 52, v.value, v.over ? cRed : color);
        right(s, kInterValue32, 300, 6, "V", cLight);
        bar(g, {10, 162, 288, 10}, v);
        scaleEnds(s, 10, 298, 176, v);
        text(s, kInterBody12, 10, 208, "MIN", cLight);
        text(s, kInterTitle16, 42, 205, v.minText, cWhite);
        text(s, kInterBody12, 164, 208, "MAX", cLight);
        text(s, kInterTitle16, 200, 205, v.maxText, cWhite);
        break;
      case Style::Analog:
        gauge(s, g, v, {154, 196}, 168, 0.95, true);
        volts(s, kInterTitle16, 300, 2, v);
        centred(s, kInterTitle16, 154, 214, "VOLTS DC", cLight);
        break;
      case Style::Scope:
        volts(s, kInterBody12, 150, 4, v);
        right(s, kInterBody12, 224, 4, v.vpp, cWhite);
        right(s, kInterBody12, 302, 4, v.freq, cWhite);
        plot(s, v, 3, 24, kFullPlotW, 192, kFullDivX, v.divY);
        text(s, kInterCaption10, 7, 26, v.scaleTop, cLight);
        text(s, kInterCaption10, 7, 201, v.scaleBottom, cLight);
        text(s, kInterBody12, 6, 221, v.timeDiv, color);
        text(s, kInterBody12, 90, 221, v.voltDiv, color);
        right(s, kInterBody12, 302, 221, v.triggered ? "TRIG" : "AUTO", v.triggered ? cGreen : cLight);
        break;
      case Style::Probe:
        volts(s, kInterTitle16, 300, 2, v);
        fullProbe(s, g, v);
        break;
      case Style::Continuity:
      case Style::Diode:
        right(s, kInterTitle16, 300, 2, v.pairText, cWhite);
        if (v.style == Style::Continuity) {
          fill(g, {10, 48, 288, 110}, 16, v.closed ? cDarkGreen : alpha(cGrey, 0.3));
          centred(s, kInterValue32, 154, 66, v.state, v.closed ? cWhite : color);
          centred(s, kInterTitle16, 154, 118, v.ohms, cWhite);
        } else {
          if (v.open) centred(s, kInterValue32, 154, 84, v.state, color);
          else number(s, kInterHuge80, 154, 48, v.value, color);
          centred(s, kInterTitle16, 154, 146, "V", cLight);
        }
        centred(s, kInterBody12, 154, 190,
                v.zeroed ? (v.style == Style::Diode ? "ANODE TO +, CATHODE TO -" : "CLOSED BELOW 1 kOhm")
                         : "NOT ZEROED: SHORT THE PROBES,",
                v.zeroed ? cLight : cYellow);
        if (!v.zeroed) centred(s, kInterBody12, 154, 208, "THEN ZERO IN THE MENU", cYellow);
        break;
      case Style::Output:
        if (!v.waveform) {
          centred(s, kInterValue32, 154, 94, v.state, v.active ? color : cLight);
          break;
        }
        right(s, kInterTitle16, 300, 2, v.state, cWhite);
        pulses(g, {20, 46, 264, 70}, 3, v);
        centred(s, kInterValue32, 154, 136, v.freq, color);
        centred(s, kInterTitle16, 154, 190, v.duty, cWhite);
        break;
    }
    marks(g, hold);
  });
}

}  // namespace Gui
