#include "output.h"

#include <driver/gpio.h>
#include <driver/ledc.h>
#include <driver/rtc_io.h>

#include "pins.h"

namespace Output {
namespace {

constexpr std::uint32_t kClockHz = 80000000;

static_assert(Pins::INPUT_COUNT - 1 <= 2 * LEDC_TIMER_MAX, "one LEDC timer per output");
bool g_running[Pins::INPUT_COUNT];  // LEDC channel in use

gpio_num_t pinOf(int input) { return (gpio_num_t)Pins::INPUTS[input].gpio; }
ledc_mode_t modeOf(int input) {
  return input <= LEDC_TIMER_MAX ? LEDC_HIGH_SPEED_MODE : LEDC_LOW_SPEED_MODE;
}
int slotOf(int input) { return (input - 1) % LEDC_TIMER_MAX; }

bool wave(int input, int hz, int duty) {
  // Duty in steps of 0.1 % or finer. More bits than needed would leave a small
  // clock divider (steps of 1/256, below 1024) and with it a wrong frequency.
  int bits = 10;
  while ((kClockHz / hz) >> bits >= 1023) ++bits;
  ledc_timer_config_t timer = {};
  timer.speed_mode = modeOf(input);
  timer.timer_num = (ledc_timer_t)slotOf(input);
  timer.duty_resolution = (ledc_timer_bit_t)bits;
  timer.freq_hz = hz;
  timer.clk_cfg = LEDC_USE_APB_CLK;
  if (ledc_timer_config(&timer) != ESP_OK) return false;
  ledc_channel_config_t channel = {};
  channel.gpio_num = pinOf(input);
  channel.speed_mode = modeOf(input);
  channel.channel = (ledc_channel_t)slotOf(input);
  channel.timer_sel = timer.timer_num;
  channel.duty = (std::uint32_t)(((std::uint64_t)duty << bits) / 100);
  g_running[input] = ledc_channel_config(&channel) == ESP_OK;
  return g_running[input];
}

}  // namespace

bool drive(int input, Signal signal, int hz, int duty) {
  if (input == 0) return false;
  const gpio_num_t pin = pinOf(input);
  const bool waveform = signal == Signal::Square || signal == Signal::Pwm;
  if (!waveform || !g_running[input]) release(input);
  if (signal == Signal::Off) return true;
  rtc_gpio_pullup_dis(pin);
  rtc_gpio_pulldown_dis(pin);
  rtc_gpio_deinit(pin);  // from the analog to the digital function of the pad
  if (waveform) return wave(input, hz, signal == Signal::Square ? 50 : duty);
  gpio_set_level(pin, signal == Signal::High);
  return gpio_set_direction(pin, GPIO_MODE_OUTPUT) == ESP_OK;
}

void release(int input) {
  if (input == 0) return;
  if (g_running[input]) ledc_stop(modeOf(input), (ledc_channel_t)slotOf(input), 0);
  g_running[input] = false;
  gpio_set_direction(pinOf(input), GPIO_MODE_DISABLE);  // also detaches the LEDC signal
}

}  // namespace Output
