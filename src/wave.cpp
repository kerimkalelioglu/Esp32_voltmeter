#include "wave.h"

#include <algorithm>
#include <cmath>

namespace Wave {
namespace {

constexpr int kMinSwing = 60;  // raw counts, about 50 mV: below this it is noise
// Between the two it may be ADC spikes: only a regular signal has a frequency.
constexpr int kSureSwing = 300;
constexpr float kMaxJitter = 0.3f;  // standard deviation of the period / period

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

}  // namespace

Stats analyse(const std::uint16_t* s, int n, float rate) {
  Stats st;
  if (n < 2) return st;
  const auto range = std::minmax_element(s, s + n);
  st.lo = *range.first;
  st.hi = *range.second;
  if (st.hi - st.lo < kMinSwing) return st;

  int rises = 0;
  float first = 0, last = 0, highTime = 0, pendingHigh = 0, squares = 0;
  edges(s, n, st,
        [&](float at) {
          if (rises++ == 0) first = at;
          else {  // the period that ends here is complete
            highTime += pendingHigh;
            squares += (at - last) * (at - last);
          }
          pendingHigh = 0;
          last = at;
        },
        [&](float at) { if (rises) pendingHigh = at - last; });
  if (rises >= 2 && last > first) {
    const float period = (last - first) / (rises - 1);
    const float variance = squares / (rises - 1) - period * period;
    st.periodic = st.hi - st.lo >= kSureSwing ||
                  variance <= kMaxJitter * kMaxJitter * period * period;
    st.hz = rate / period;
    st.duty = highTime / (last - first);
  }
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
