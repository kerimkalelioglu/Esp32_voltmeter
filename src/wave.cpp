#include "wave.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Wave {
namespace {

constexpr int kMinSwing = 60;  // raw counts, about 50 mV: below this it is noise
// The ESP32 ADC gives single wrong samples, up to about 110 counts off, a few
// in a hundred. The levels ignore them; larger ones are taken for real pulses.
constexpr int kSpike = 200;
constexpr int kGlitch = 8;
constexpr float kIgnored = 0.02f;  // share of the samples at each end
constexpr float kPeriodTolerance = 0.25f;
constexpr float kMinPulse = 1.1f, kSurePulse = 2.5f;  // samples
constexpr float kShortShare = 0.15f;                 // of the period
constexpr float kRegular = 0.8f;  // share of equal periods in a regular signal

int hysteresis(const Stats& st) { return std::max((st.hi - st.lo) / 5, kMinSwing / 4); }

// Exact position between i-1 and i where the signal passes `level`.
float crossing(const std::uint16_t* s, int i, float level) {
  const float a = s[i - 1], b = s[i];
  return b == a ? (float)i : i - 1 + std::clamp((level - a) / (b - a), 0.0f, 1.0f);
}

// Calls onRise(position) for every rising edge, onFall(position) for every falling one.
template <typename Rise, typename Fall>
void edges(const std::uint16_t* s, int n, const Stats& st, Rise onRise, Fall onFall) {
  const float mid = (st.lo + st.hi) / 2.0f;
  const float h = hysteresis(st);
  int state = 0;  // unknown until the signal has left the hysteresis band
  float up = 0, down = 0;
  for (int i = 1; i < n; ++i) {
    if (s[i - 1] <= mid && s[i] > mid) up = crossing(s, i, mid);
    if (s[i - 1] >= mid && s[i] < mid) down = crossing(s, i, mid);
    if (s[i] > mid + h) {
      if (state < 0) onRise(up);
      state = 1;
    } else if (s[i] < mid - h) {
      if (state > 0) onFall(down);
      state = -1;
    }
  }
}

// A signal edge during a conversion often makes the ADC read 0: "95 95 0 252".
// Between a low and a high sample such a value is impossible.
void repairEdges(std::uint16_t* s, int n) {
  for (int i = 1; i < n - 1; ++i) {
    const int lo = std::min(s[i - 1], s[i + 1]), hi = std::max(s[i - 1], s[i + 1]);
    if (s[i] <= kGlitch && s[i] < lo && lo - s[i] < hi - lo) s[i] = lo;
  }
}

void levels(const std::uint16_t* s, int n, Stats& st) {
  constexpr int kShift = 2;
  std::uint16_t count[4096 >> kShift] = {};
  int min = 4095, max = 0;
  for (int i = 0; i < n; ++i) {
    const int v = std::min<int>(s[i], 4095);
    ++count[v >> kShift];
    min = std::min(min, v);
    max = std::max(max, v);
  }
  const int ignored = (int)(n * kIgnored);
  int lo = 0, hi = (4096 >> kShift) - 1;
  for (int sum = count[lo]; sum <= ignored; sum += count[lo]) ++lo;
  for (int sum = count[hi]; sum <= ignored; sum += count[hi]) --hi;
  // The ends of the range stay exact, they are used to detect an overload.
  st.lo = lo == 0 ? min : std::max(min, lo << kShift);
  st.hi = hi == (4096 >> kShift) - 1 ? max : std::min(max, (hi << kShift) + 3);
  if (st.lo - min > kSpike) st.lo = min;
  if (max - st.hi > kSpike) st.hi = max;
}

// Frequency and duty; false when the periods are not equal. A few wrong edges
// do no harm: only periods close to the median count.
bool measure(const std::uint16_t* s, int n, float rate, Stats& st) {
  std::vector<float> rises;
  float high = 0, pending = 0;
  edges(s, n, st,
        [&](float at) {
          if (!rises.empty()) high += pending;
          pending = 0;
          rises.push_back(at);
        },
        [&](float at) { if (!rises.empty()) pending = at - rises.back(); });
  if (rises.size() < 2) return false;
  const float span = rises.back() - rises.front();
  std::vector<float> periods;
  for (std::size_t i = 1; i < rises.size(); ++i) periods.push_back(rises[i] - rises[i - 1]);
  const auto middle = periods.begin() + periods.size() / 2;
  std::nth_element(periods.begin(), middle, periods.end());
  const float median = *middle;
  const float tolerance = std::max(1.0f, median * kPeriodTolerance);
  // A regular signal has no longer pause at the ends either. This finds the
  // few wrong edges of a signal slower than the window.
  const float longest = median + tolerance;
  if (rises.front() > longest || n - 1 - rises.back() > longest) return false;
  float sum = 0;
  int equal = 0;
  for (const float p : periods) {
    if (std::fabs(p - median) > tolerance) continue;
    sum += p;
    ++equal;
  }
  if (equal < kRegular * periods.size() || sum <= 0) return false;
  // Pulses or gaps of about one sample that are far apart: others between them
  // were probably missed, and the frequency would be a fraction of the real one.
  const float high1 = high * median / span;  // per period
  const float width = std::min(high1, median - high1);
  if (width < kMinPulse || (width < kSurePulse && width < kShortShare * median)) return false;
  st.periodic = true;
  // Whole periods in the span, so that the interpolation errors cancel.
  st.hz = rate * std::max(1.0f, std::round(span * equal / sum)) / span;
  st.duty = high / span;
  return true;
}

}  // namespace

Stats analyse(const std::uint16_t* samples, int n, float rate) {
  Stats st;
  if (n < 2) return st;
  std::vector<std::uint16_t> s(samples, samples + n);
  repairEdges(s.data(), n);
  levels(s.data(), n, st);
  if (st.hi - st.lo < kMinSwing || measure(s.data(), n, rate, st)) return st;
  // Slow signals have many wrong samples per period: take them out. This would
  // destroy the pulses of a fast signal, which is why it comes second.
  std::vector<std::uint16_t> clean(s);
  for (int i = 1; i < n - 1; ++i)
    clean[i] = std::max(std::min(s[i - 1], s[i]), std::min(std::max(s[i - 1], s[i]), s[i + 1]));
  measure(clean.data(), n, rate, st);
  return st;
}

void trace(const std::uint16_t* s, int n, float samplesPerColumn, int columns,
           const Stats& stats, Trace& out) {
  out.columns = 0;
  out.triggered = false;
  columns = std::min(columns, kMaxColumns);
  const float width = samplesPerColumn * columns;
  if (n < 2) return;

  float start = std::max(0.0f, n - 1 - width);
  if (stats.hi - stats.lo >= kMinSwing) {
    edges(s, n, stats,
          [&](float at) {
            if (at + width <= n - 1) {
              start = at;
              out.triggered = true;
            }
          },
          [](float) {});
  }
  const auto value = [&](float x) {
    const int i = std::clamp((int)x, 0, n - 2);
    return s[i] + (s[i + 1] - s[i]) * std::clamp(x - i, 0.0f, 1.0f);
  };
  for (int c = 0; c < columns; ++c) {
    const float a = start + c * samplesPerColumn, b = a + samplesPerColumn;
    if (a > n - 1) break;
    const float va = value(a), vb = value(b);
    float lo = std::min(va, vb), hi = std::max(va, vb);
    for (int i = (int)a + 1; i <= (int)b && i < n; ++i) {
      lo = std::min<float>(lo, s[i]);
      hi = std::max<float>(hi, s[i]);
    }
    out.lo[c] = (std::uint16_t)lo;
    out.hi[c] = (std::uint16_t)hi;
    out.columns = c + 1;
  }
}

}  // namespace Wave
