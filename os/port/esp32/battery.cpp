#include "hal/hal.h"

#if defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3))
#include "port/esp32/studio_peripherals.h"
#endif
#if !defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_HELTEC_V3) || defined(ARCLET_BOARD_KODECK_V05))
#include <atomic>
#endif
#if defined(ARCLET_BOARD_HELTEC_V3)
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>

#include "hal/bus.h"
#endif

namespace arclet::hal {

#if defined(ARCLET_BOARD_KODECK_V05)
int adcReadMillivolts(int pin);  // shares the ADC1 driver with the sticks
#endif

#if !defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_HELTEC_V3) || defined(ARCLET_BOARD_KODECK_V05))
namespace {

constexpr uint32_t kSampleIntervalUs = 5000000;
std::atomic<int> percent{-1};
std::atomic<bool> usbPower{false};

int estimatePercent(int millivolts) {
  if (millivolts < 2800 || millivolts > 4350) return -1;
  // Rough single-cell LiPo estimate. Voltage varies with load and charge current.
  constexpr int voltage[] = {3300, 3500, 3650, 3750, 3850, 4000, 4200};
  constexpr int charge[] = {0, 5, 15, 35, 60, 82, 100};
  if (millivolts <= voltage[0]) return charge[0];
  for (unsigned i = 1; i < sizeof voltage / sizeof voltage[0]; ++i) {
    if (millivolts <= voltage[i]) {
      return charge[i - 1] + (millivolts - voltage[i - 1]) * (charge[i] - charge[i - 1]) /
                                 (voltage[i] - voltage[i - 1]);
    }
  }
  return 100;
}

#if defined(ARCLET_BOARD_HELTEC_V3)
constexpr int kDividerEnable = 37;
constexpr auto kBatteryChannel = ADC_CHANNEL_0;  // ADC1_CH0, GPIO1
constexpr auto kAttenuation = ADC_ATTEN_DB_2_5;
constexpr auto kBitWidth = ADC_BITWIDTH_12;
constexpr uint32_t kSettleUs = 250000;  // high-impedance divider and its filter capacitor
adc_oneshot_unit_handle_t adc = nullptr;
adc_cali_handle_t calibration = nullptr;
uint32_t enabledAt = 0;
uint32_t lastSample = 0;
bool dividerEnabled = false;

void sample(void *) {
  const uint32_t now = micros();
  if (!dividerEnabled) {
    if (now - lastSample < kSampleIntervalUs) return;
    // V3/V3.1 idle high; V3.2 idles low. The board's resistor sets the idle level.
    gpioOutput(kDividerEnable, !gpioRead(kDividerEnable));
    enabledAt = now;
    dividerEnabled = true;
    return;
  }
  if (now - enabledAt < kSettleUs) return;

  constexpr int kSamples = 8;
  int total = 0, count = 0;
  for (int i = 0; i < kSamples; ++i) {
    int raw;
    if (adc_oneshot_read(adc, kBatteryChannel, &raw) == ESP_OK) {
      total += raw;
      ++count;
    }
  }
  gpioInput(kDividerEnable, false);
  dividerEnabled = false;
  lastSample = now;

  int dividerMv;
  if (count >= kSamples / 2 &&
      adc_cali_raw_to_voltage(calibration, (total + count / 2) / count, &dividerMv) == ESP_OK) {
    // 390 kΩ over 100 kΩ on the board.
    percent.store(estimatePercent((dividerMv * 49 + 5) / 10), std::memory_order_relaxed);
  }
}
#else
constexpr uint32_t kRetryIntervalUs = 200000;  // try again quickly until the first valid read
uint32_t lastSample = 0;
// VBUS before the diode through 100 kΩ over 100 kΩ: about 2.5 V with USB, 0 V without.
// The battery never shows up on this pin, so it tells only whether USB is plugged in.
constexpr int kUsbDetectPin = 2;
constexpr int kUsbPresentMv = 1500;
uint32_t lastUsb = 0;

void sample(void *) {
  const uint32_t now = micros();
  if (!lastUsb || now - lastUsb >= 1000000) {
    lastUsb = now;
    const int mv = adcReadMillivolts(kUsbDetectPin);
    if (mv >= 0) usbPower.store(mv >= kUsbPresentMv, std::memory_order_relaxed);
  }
  const uint32_t interval =
      percent.load(std::memory_order_relaxed) < 0 ? kRetryIntervalUs : kSampleIntervalUs;
  if (lastSample && now - lastSample < interval) return;
  lastSample = now;
  constexpr int kBatteryPin = 1;
  constexpr int kSamples = 8;
  int total = 0, count = 0;
  for (int i = 0; i < kSamples; ++i) {
    const int mv = adcReadMillivolts(kBatteryPin);
    if (mv >= 0) {
      total += mv;
      ++count;
    }
  }
  // 100 kΩ over 100 kΩ on the board.
  percent.store(count >= kSamples / 2 ? estimatePercent((total * 2 + count / 2) / count) : -1,
                std::memory_order_relaxed);
}
#endif

}  // namespace

void batteryBegin() {
#if defined(ARCLET_BOARD_HELTEC_V3)
  // This profile has no analog sticks; the Heltec battery monitor owns ADC1.
  adc_oneshot_unit_init_cfg_t unit{};
  unit.unit_id = ADC_UNIT_1;
  adc_oneshot_chan_cfg_t channel{};
  channel.atten = kAttenuation;
  channel.bitwidth = kBitWidth;
  adc_cali_curve_fitting_config_t config{};
  config.unit_id = unit.unit_id;
  config.chan = kBatteryChannel;
  config.atten = channel.atten;
  config.bitwidth = channel.bitwidth;
  if (adc_oneshot_new_unit(&unit, &adc) != ESP_OK) return;
  if (adc_oneshot_config_channel(adc, kBatteryChannel, &channel) != ESP_OK ||
      adc_cali_create_scheme_curve_fitting(&config, &calibration) != ESP_OK) {
    adc_oneshot_del_unit(adc);
    adc = nullptr;
    return;
  }
  gpioInput(kDividerEnable, false);
  lastSample = micros() - kSampleIntervalUs;
  timerPeriodic("battery", kSettleUs, sample, nullptr);
#else
  // The first read after power-on can catch the divider while it is still
  // settling. Start the timer fast; sample() backs off to 5 s after a valid read.
  sample(nullptr);
  timerPeriodic("battery", kRetryIntervalUs, sample, nullptr);
#endif
}

int batteryPercent() { return percent.load(std::memory_order_relaxed); }
bool externalPower() { return usbPower.load(std::memory_order_relaxed); }
#elif defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3))
void batteryBegin() {}
int batteryPercent() { return studio::batteryReading().percent; }
bool externalPower() {
#if defined(ARCLET_STUDIO_S3)
  const auto power = studio::batteryReading().power;
  return power == studio::BatteryPower::Charging || power == studio::BatteryPower::Full;
#else
  return false;
#endif
}
#if defined(ARCLET_STUDIO_S3)
bool studioBatteryFull() { return studio::batteryReading().power == studio::BatteryPower::Full; }
#endif
#else
void batteryBegin() {}
int batteryPercent() { return -1; }
bool externalPower() { return false; }
#endif

}  // namespace arclet::hal
