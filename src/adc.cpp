#include "adc.h"

#include <Arduino.h>
#include <driver/gptimer.h>
#include <driver/rtc_io.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_continuous.h>
#include <esp_adc/adc_oneshot.h>
#include <esp_private/sar_periph_ctrl.h>
#include <hal/adc_ll.h>

#include "pins.h"

namespace Adc {
namespace {

constexpr int kN = Pins::INPUT_COUNT;
constexpr int kFastHz = 100000;
constexpr int kSlowHz = 2500;  // each; one conversion every 80 us, it takes about 40
constexpr int kFastRing = 16384, kSlowRing = 2048;  // powers of two
constexpr int kFrameBytes = 1024;
constexpr float kRawLow = 2.0f;
constexpr float kRawHigh = 4090.0f;

struct Input {
  adc_unit_t unit;
  adc_channel_t channel;
  std::uint16_t* ring = nullptr;
  std::uint32_t mask = 0;
  volatile std::uint32_t head = 0;  // samples written so far
  int blockLen = 0;                 // 40 ms: two 50 Hz periods
  // Block in progress, used by the sampling code only
  std::uint32_t sum = 0;
  int count = 0;
  bool high = false;
  volatile int rawLow = 0, rawHigh = 4096;
  volatile std::uint32_t pulses = 0;
  // Finished blocks, guarded by g_mux
  std::uint32_t blocks = 0;
  std::uint32_t last = 0, lo = 0, hi = 0;  // sums of blockLen samples
};

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
Input g_in[kN];
Reading g_readings[kN];
std::int16_t* g_mv[2] = {};  // raw -> mV per ADC unit
adc_oneshot_unit_handle_t g_adc2 = nullptr;
adc_continuous_handle_t g_dma = nullptr;
volatile bool g_frozen = false;
volatile bool g_sim = false;
volatile std::uint32_t g_missed = 0, g_overruns = 0;
std::int16_t g_sine[256];

// Test signals: 1 kHz sine, 50 Hz sine, 300 Hz pulse, slow ramp, steady 2.5 V, 100 Hz triangle.
int IRAM_ATTR simSample(int i, std::uint32_t n) {
  switch (i) {
    case 0: return 1900 + g_sine[(n * 256 / 100) & 255];
    case 1: return 1700 + g_sine[(n * 256 / 50) & 255] / 2;
    case 2: return (n * 300 % kSlowHz) < 750 ? 3900 : 0;
    case 3: return (n / 4) % 4096;
    case 4: return 2900 + (int)(n * 7919 % 9) - 4;
    default: return 500 + 200 * (int)min(n % 25, 25 - n % 25);
  }
}

// Also runs in the timer interrupt: IRAM, integers only.
void IRAM_ATTR push(Input& in, int raw) {
  if (!g_frozen) {
    in.ring[in.head & in.mask] = (std::uint16_t)raw;
    in.head = in.head + 1;
    if (in.high) {
      if (raw <= in.rawLow) in.high = false;
    } else if (raw >= in.rawHigh) {
      in.high = true;
      in.pulses = in.pulses + 1;
    }
  }
  in.sum += raw;
  if (++in.count < in.blockLen) return;
  const std::uint32_t sum = in.sum;
  in.sum = 0;
  in.count = 0;
  portENTER_CRITICAL_SAFE(&g_mux);
  if (in.blocks == 0 || sum < in.lo) in.lo = sum;
  if (in.blocks == 0 || sum > in.hi) in.hi = sum;
  in.last = sum;
  in.blocks = in.blocks + 1;
  portEXIT_CRITICAL_SAFE(&g_mux);
}

void fastTask(void*) {
  static std::uint8_t frame[kFrameBytes];
  Input& in = g_in[0];
  std::uint32_t n = 0;
  for (;;) {
    std::uint32_t got = 0;
    // An overrun only loses samples; the next frames are good again.
    if (adc_continuous_read(g_dma, frame, sizeof(frame), &got, portMAX_DELAY) != ESP_OK) {
      g_overruns = g_overruns + 1;
      continue;
    }
    const auto* s = reinterpret_cast<const adc_digi_output_data_t*>(frame);
    const int count = got / sizeof(adc_digi_output_data_t);
    // The ESP32 stores DMA samples in swapped pairs.
    for (int i = 0; i < count; ++i, ++n) push(in, g_sim ? simSample(0, n) : s[i ^ 1].type1.data);
  }
}

// Every 80 us: takes the finished ADC2 conversion and starts the next input.
// Waiting for conversions in a task was no good: while the display fills the
// PSRAM that code stalls for milliseconds, and the scope showed gaps.
// No discarded conversion after switching: with a 22k source the previous input
// shifts the result by less than 1 count (measured).
bool IRAM_ATTR onTick(gptimer_handle_t, const gptimer_alarm_event_data_t*, void*) {
  static int input = 0;  // conversion in progress, 0 = none yet
  static std::uint32_t round = 0;
  static int previous[kN];
  if (input) {
    if (adc_oneshot_ll_get_event(ADC_LL_EVENT_ADC2_ONESHOT_DONE))
      previous[input] = adc_oneshot_ll_get_raw_result(ADC_UNIT_2) & 4095;
    else
      g_missed = g_missed + 1;  // repeat the old value to keep the time axis
    push(g_in[input], g_sim ? simSample(input, round) : previous[input]);
  }
  if (++input == kN) {
    input = 1;
    ++round;
  }
  adc_oneshot_ll_set_channel(ADC_UNIT_2, g_in[input].channel);
  adc_oneshot_ll_start(ADC_UNIT_2);
  return false;
}

// Runs on core 0 so that the timer interrupt is served there.
void startSlow(void* result) {
  // One driver conversion per input sets up attenuation, width and the
  // controller; after that the interrupt owns ADC2.
  bool ok = true;
  for (int i = 1; i < kN; ++i) {
    int raw = 0;
    ok = ok && adc_oneshot_read(g_adc2, g_in[i].channel, &raw) == ESP_OK;
  }
  sar_periph_ctrl_adc_oneshot_power_acquire();  // never released
  gptimer_handle_t timer = nullptr;
  gptimer_config_t cfg = {};
  cfg.clk_src = GPTIMER_CLK_SRC_DEFAULT;
  cfg.direction = GPTIMER_COUNT_UP;
  cfg.resolution_hz = 1000000;
  gptimer_event_callbacks_t callbacks = {};
  callbacks.on_alarm = onTick;
  gptimer_alarm_config_t alarm = {};
  alarm.alarm_count = 1000000 / (kSlowHz * (kN - 1));
  alarm.flags.auto_reload_on_alarm = true;
  ok = ok && gptimer_new_timer(&cfg, &timer) == ESP_OK &&
       gptimer_register_event_callbacks(timer, &callbacks, nullptr) == ESP_OK &&
       gptimer_set_alarm_action(timer, &alarm) == ESP_OK && gptimer_enable(timer) == ESP_OK &&
       gptimer_start(timer) == ESP_OK;
  *static_cast<volatile int*>(result) = ok ? 1 : -1;
  vTaskDelete(nullptr);
}

bool makeTable(adc_unit_t unit) {
  adc_cali_line_fitting_config_t cfg = {};
  cfg.unit_id = unit;
  cfg.atten = ADC_ATTEN_DB_12;
  cfg.bitwidth = ADC_BITWIDTH_12;
  cfg.default_vref = 1100;
  adc_cali_handle_t cali = nullptr;
  if (adc_cali_create_scheme_line_fitting(&cfg, &cali) != ESP_OK) return false;
  g_mv[unit] = new std::int16_t[4096];
  for (int raw = 0; raw < 4096; ++raw) {
    int mv = 0;
    adc_cali_raw_to_voltage(cali, raw, &mv);
    g_mv[unit][raw] = (std::int16_t)mv;
  }
  adc_cali_delete_scheme_line_fitting(cali);
  return true;
}

bool startDma() {
  adc_continuous_handle_cfg_t handle = {};
  handle.max_store_buf_size = kFrameBytes * 16;
  handle.conv_frame_size = kFrameBytes;
  if (adc_continuous_new_handle(&handle, &g_dma) != ESP_OK) return false;
  adc_digi_pattern_config_t pattern = {};
  pattern.atten = ADC_ATTEN_DB_12;
  pattern.channel = g_in[0].channel;
  pattern.unit = ADC_UNIT_1;
  pattern.bit_width = ADC_BITWIDTH_12;
  adc_continuous_config_t cfg = {};
  cfg.pattern_num = 1;
  cfg.adc_pattern = &pattern;
  cfg.sample_freq_hz = kFastHz;
  cfg.conv_mode = ADC_CONV_SINGLE_UNIT_1;
  cfg.format = ADC_DIGI_OUTPUT_FORMAT_TYPE1;
  return adc_continuous_config(g_dma, &cfg) == ESP_OK && adc_continuous_start(g_dma) == ESP_OK;
}

}  // namespace

bool begin() {
  for (int i = 0; i < 256; ++i) g_sine[i] = (std::int16_t)(1200 * sinf(i * 2 * PI / 256));
  if (!makeTable(ADC_UNIT_1) || !makeTable(ADC_UNIT_2)) return false;

  adc_oneshot_unit_init_cfg_t unit = {};
  unit.unit_id = ADC_UNIT_2;
  if (adc_oneshot_new_unit(&unit, &g_adc2) != ESP_OK) return false;
  for (int i = 0; i < kN; ++i) {
    Input& in = g_in[i];
    if (adc_oneshot_io_to_channel(Pins::INPUTS[i].gpio, &in.unit, &in.channel) != ESP_OK)
      return false;
    if (in.unit != (i == 0 ? ADC_UNIT_1 : ADC_UNIT_2)) return false;
    in.ring = new std::uint16_t[ringSize(i)]();
    in.mask = ringSize(i) - 1;
    in.blockLen = (int)rate(i) / 25;
    if (i == 0) continue;
    adc_oneshot_chan_cfg_t cfg = {};
    cfg.atten = ADC_ATTEN_DB_12;
    cfg.bitwidth = ADC_BITWIDTH_12;
    if (adc_oneshot_config_channel(g_adc2, in.channel, &cfg) != ESP_OK) return false;
  }
  if (!startDma()) return false;

  // All sampling runs on core 0; the display and the menus run on core 1.
  volatile int slowState = 0;
  xTaskCreatePinnedToCore(startSlow, "adc_slow", 4096, (void*)&slowState, 12, nullptr, 0);
  while (slowState == 0) delay(1);
  xTaskCreatePinnedToCore(fastTask, "adc_fast", 4096, nullptr, 11, nullptr, 0);
  return slowState > 0;
}

bool update() {
  bool fresh = false;
  for (int i = 0; i < kN; ++i) {
    Input& in = g_in[i];
    portENTER_CRITICAL(&g_mux);
    const bool ready = in.blocks > 0;
    const std::uint32_t last = in.last, lo = in.lo, hi = in.hi;
    in.blocks = 0;
    portEXIT_CRITICAL(&g_mux);
    if (!ready) continue;
    fresh = true;
    Reading& r = g_readings[i];
    const float n = in.blockLen;
    r.raw = last / n;
    r.mv = toMillivolts(i, r.raw);
    r.loMv = toMillivolts(i, lo / n);
    r.hiMv = toMillivolts(i, hi / n);
    r.state = r.raw < kRawLow ? State::Low : r.raw > kRawHigh ? State::High : State::Ok;
  }
  return fresh;
}

const Reading& reading(int input) { return g_readings[input]; }
float rate(int input) { return input == 0 ? kFastHz : kSlowHz; }
int ringSize(int input) { return input == 0 ? kFastRing : kSlowRing; }

int capture(int input, std::uint16_t* out, int n) {
  const Input& in = g_in[input];
  // Leave room for what the sampling task may overwrite while copying.
  n = min(n, ringSize(input) - (g_frozen ? 0 : ringSize(input) / 16));
  const std::uint32_t head = in.head;
  n = (int)min<std::uint32_t>(n, head);
  for (int i = 0; i < n; ++i) out[i] = in.ring[(head - n + i) & in.mask];
  return n;
}

void freeze(bool on) { g_frozen = on; }

// The table holds integers; interpolate to keep the resolution gained by averaging.
float toMillivolts(int input, float raw) {
  const std::int16_t* t = g_mv[g_in[input].unit];
  const int base = constrain((int)raw, 0, 4094);
  return t[base] + (t[base + 1] - t[base]) * (raw - base);
}

int toRaw(int input, float mv) {
  const std::int16_t* t = g_mv[g_in[input].unit];
  int lo = 0, hi = 4096;
  while (lo < hi) {
    const int mid = (lo + hi) / 2;
    if (t[mid] < mv) lo = mid + 1;
    else hi = mid;
  }
  return lo;  // 4096: above the range
}

void setLogicLevels(int input, int rawLow, int rawHigh) {
  g_in[input].rawLow = rawLow;
  g_in[input].rawHigh = rawHigh;
}

std::uint32_t pulses(int input) { return g_in[input].pulses; }
void clearPulses(int input) { g_in[input].pulses = 0; }

std::uint32_t missed() { return g_missed; }
std::uint32_t overruns() { return g_overruns; }

void setPin(int input, Pin mode) {
  if (input == 0) return;
  const auto pin = (gpio_num_t)Pins::INPUTS[input].gpio;
  // The pad stays in its analog (RTC) function, so the ADC keeps reading it.
  rtc_gpio_init(pin);
  rtc_gpio_set_level(pin, mode == Pin::DriveHigh);
  rtc_gpio_pullup_dis(pin);
  rtc_gpio_pulldown_dis(pin);
  rtc_gpio_set_direction(pin, mode == Pin::DriveHigh ? RTC_GPIO_MODE_OUTPUT_ONLY
                                                     : RTC_GPIO_MODE_DISABLED);
}

void simulate(bool on) { g_sim = on; }
bool simulated() { return g_sim; }

}  // namespace Adc
