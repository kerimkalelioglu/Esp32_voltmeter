#pragma once
// Waveform analysis on raw samples: frequency, duty, trigger, scope trace.
// Plain C++.

#include <cstdint>

namespace Wave {

struct Stats {
  int lo = 0, hi = 0;
  bool periodic = false;  // hz and duty are valid
  float hz = 0;
  float duty = 0;  // 0..1, above the middle level
};

Stats analyse(const std::uint16_t* s, int n, float rate);

constexpr int kMaxColumns = 300;

struct Trace {
  int columns = 0;
  bool triggered = false;
  std::uint16_t lo[kMaxColumns];  // raw range covered by each pixel column
  std::uint16_t hi[kMaxColumns];
};

// Newest stretch of `columns * samplesPerColumn` samples; starts at a rising
// edge through the middle level when there is one.
void trace(const std::uint16_t* s, int n, float samplesPerColumn, int columns,
           const Stats& stats, Trace& out);

}  // namespace Wave
