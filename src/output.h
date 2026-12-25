#pragma once
// Signals on the channel pins. Input 0 (GPIO35) is input only and cannot do this.

#include <cstdint>

namespace Output {

enum class Signal : std::uint8_t { Off, Low, High, Square, Pwm };
constexpr int kSignals = 5;

// The upper limit comes from the capacitor on the pin: 22 nF takes a few us to charge.
constexpr int kMinHz = 1, kMaxHz = 20000;
constexpr int kMinDuty = 1, kMaxDuty = 99;  // percent

// Drives the pin. Every input has a timer of its own, so frequencies are independent.
bool drive(int input, Signal signal, int hz, int duty);

// Stops the signal and disconnects the pin; Adc::setPin() then sets it up for measuring.
void release(int input);

}  // namespace Output
