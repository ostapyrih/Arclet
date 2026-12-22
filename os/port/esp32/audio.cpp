// HAL sound output on ESP32 / ESP32-S3: drives the portable mixer (engine/mixer)
// and sends it to whatever the board has.
//   NONE          mixer timing still runs (1 kHz control), nothing is heard
//   PIEZO         channel 0 as a square wave on one pin (LEDC)
//   DAC_INTERNAL  all channels, 8-bit DAC, 22 kHz (ESP32 only: the S3 has no DAC)
//   I2S           all channels, 16-bit I2S amplifier, 22 kHz
#include <driver/ledc.h>
#include <driver/i2s_std.h>
#include <soc/soc_caps.h>
#if SOC_DAC_SUPPORTED
#include <driver/dac_continuous.h>
#endif
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "engine/mixer.h"
#include "hal/bus.h"
#include "hal/hal.h"

#if defined(ARCLET_STUDIO_QEMU) && (defined(ARCLET_BOARD_KODECK_V05) || defined(ARCLET_STUDIO_S3))
#define ARCLET_STUDIO_AUDIO
#include <driver/uart.h>
#include "port/esp32/studio_peripherals.h"
#endif

namespace arclet::hal {

namespace mixer = engine::mixer;

namespace {
AudioKind g_kind = AudioKind::NONE;
int8_t g_pin = -1;
uint32_t g_piezo_hz = 0;
esp_timer_handle_t g_timer = nullptr;
i2s_chan_handle_t g_i2s = nullptr;
#if SOC_DAC_SUPPORTED
dac_continuous_handle_t g_dac = nullptr;
#endif
const char *g_name = "none";

#ifdef ARCLET_STUDIO_AUDIO
bool g_studioAudio = false;
bool beginStudioAudio() {
  static_assert(mixer::kRate == 22050);  // Matches the SDL receiver.
  return uart_set_baudrate(UART_NUM_1, 921600) == ESP_OK &&
         uart_driver_install(UART_NUM_1, 256, 1024, 0, nullptr, 0) == ESP_OK;
}
#endif

// Piezo: LEDC square wave, 50 % duty; 0 Hz = silent.
constexpr ledc_mode_t kLedcMode = LEDC_LOW_SPEED_MODE;
bool piezoBegin(int pin) {
  ledc_timer_config_t t = {};
  t.speed_mode = kLedcMode;
  t.duty_resolution = LEDC_TIMER_10_BIT;
  t.timer_num = LEDC_TIMER_0;
  t.freq_hz = 1000;
  t.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&t) != ESP_OK) return false;
  ledc_channel_config_t c = {};
  c.gpio_num = pin;
  c.speed_mode = kLedcMode;
  c.channel = LEDC_CHANNEL_0;
  c.timer_sel = LEDC_TIMER_0;
  c.duty = 0;
  return ledc_channel_config(&c) == ESP_OK;
}
void piezoTone(uint32_t hz) {
  if (hz) ledc_set_freq(kLedcMode, LEDC_TIMER_0, hz);
  ledc_set_duty(kLedcMode, LEDC_CHANNEL_0, hz ? 512 : 0);
  ledc_update_duty(kLedcMode, LEDC_CHANNEL_0);
}

// 1 kHz: note lengths, sequences and music rows; the piezo follows channel 0.
void onControl(void *) {
  mixer::control(hal::millis());
  if (g_kind == AudioKind::PIEZO) {
    const auto v = mixer::channel0();
    const uint32_t hz = (v.on && v.volume) ? v.hz : 0;
    if (hz != g_piezo_hz) {
      g_piezo_hz = hz;
      piezoTone(hz);
    }
  }
}

// PCM outputs: render and block on the DMA queue (that is the pacing).
void pcmTask(void *) {
  constexpr int kN = 256;
  static int16_t pcm[kN];
  static int16_t stereo[kN * 2];
  static uint8_t dac8[kN];
#ifdef ARCLET_STUDIO_AUDIO
  TickType_t next = xTaskGetTickCount();
  unsigned remainder = 0;
  int tail = 0;
#endif
  for (;;) {
    mixer::render(pcm, kN);
    size_t written = 0;
#ifdef ARCLET_STUDIO_AUDIO
    if (g_studioAudio) {
      // Each byte costs the host time, so a long silence is not sent. Its beginning is:
      // the player on the host collects 60 ms before it starts, and a short beep needs that.
      constexpr int kTail = 8;
      bool silent = true;
      for (int i = 0; i < kN && silent; i++) silent = !pcm[i];
      if (!silent) tail = kTail;
      if (tail) {
        uart_write_bytes(UART_NUM_1, pcm, sizeof pcm);
        --tail;
      }
      remainder += kN * configTICK_RATE_HZ;
      const TickType_t period = remainder / mixer::kRate;
      remainder %= mixer::kRate;
      if (!xTaskDelayUntil(&next, period)) {
        // A slow host is late. Catching up would leave this core to nobody else, and the
        // system would never start: lose the time and let the others run.
        vTaskDelay(period);
        next = xTaskGetTickCount();
      }
      continue;
    }
#endif
#ifdef ARCLET_STUDIO_QEMU
    // Consume PCM at the normal rate without an emulated I2S amplifier.
    hal::delayMs(kN * 1000 / mixer::kRate);
#endif
    if (g_i2s) {
      for (int i = 0; i < kN; i++) stereo[2 * i] = stereo[2 * i + 1] = pcm[i];
      i2s_channel_write(g_i2s, stereo, sizeof stereo, &written, portMAX_DELAY);
    }
#if SOC_DAC_SUPPORTED
    else if (g_dac) {
      for (int i = 0; i < kN; i++) dac8[i] = uint8_t((pcm[i] >> 8) + 128);
      dac_continuous_write(g_dac, dac8, sizeof dac8, &written, -1);
    }
#endif
    (void)dac8;
  }
}

bool dacOn() {
#if SOC_DAC_SUPPORTED
  return g_dac != nullptr;
#else
  return false;
#endif
}

bool beginI2s(const AudioOutput &o) {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan.dma_frame_num = 256;
  if (i2s_new_channel(&chan, &g_i2s, nullptr) != ESP_OK) return false;
  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(mixer::kRate);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = gpio_num_t(o.bclk);
  std.gpio_cfg.ws = gpio_num_t(o.ws);
  std.gpio_cfg.dout = gpio_num_t(o.pin);
  std.gpio_cfg.din = I2S_GPIO_UNUSED;
  if (i2s_channel_init_std_mode(g_i2s, &std) != ESP_OK || i2s_channel_enable(g_i2s) != ESP_OK) {
    i2s_del_channel(g_i2s);
    g_i2s = nullptr;
    return false;
  }
  return true;
}

bool beginDac(const AudioOutput &o) {
#if !SOC_DAC_SUPPORTED
  (void)o;
  return false;
#else
  dac_continuous_config_t cfg = {};
  cfg.chan_mask = o.pin == 26 ? DAC_CHANNEL_MASK_CH1 : DAC_CHANNEL_MASK_CH0;  // GPIO 25 = CH0
  cfg.desc_num = 4;
  cfg.buf_size = 512;
  cfg.freq_hz = mixer::kRate;
  cfg.offset = 0;
  cfg.clk_src = DAC_DIGI_CLK_SRC_DEFAULT;
  cfg.chan_mode = DAC_CHANNEL_MODE_SIMUL;
  if (dac_continuous_new_channels(&cfg, &g_dac) != ESP_OK) return false;
  if (dac_continuous_enable(g_dac) != ESP_OK) { dac_continuous_del_channels(g_dac); g_dac = nullptr; return false; }
  return true;
#endif
}
}  // namespace

bool audioBegin(const AudioOutput &o) {
  if (o.enable >= 0) {  // e.g. MAX98357A SD_MODE: high = on
    gpioOutput(o.enable, o.kind != AudioKind::NONE);
  }
  bool ok = true;
  switch (o.kind) {
    case AudioKind::NONE: break;
    case AudioKind::PIEZO:
      ok = o.pin >= 0 && piezoBegin(o.pin);
      if (ok) { piezoTone(0); g_pin = o.pin; g_name = "piezo"; }
      break;
    case AudioKind::DAC_INTERNAL: ok = beginDac(o); if (ok) g_name = "DAC"; break;
    case AudioKind::I2S:
#ifdef ARCLET_STUDIO_QEMU
      g_name = "Studio mixer (silent)";
#ifdef ARCLET_STUDIO_AUDIO
      if (studio::peripheralConfig() & studio::kAudio) {
        g_studioAudio = beginStudioAudio();
        if (g_studioAudio) g_name = "Studio mixer (PCM)";
      }
#endif
#else
      ok = beginI2s(o);
      if (ok) g_name = "I2S";
#endif
      break;
  }
  g_kind = ok ? o.kind : AudioKind::NONE;
  if (!ok) hal::log("[audio] output failed to start, sound is off\n");

  esp_timer_create_args_t args = {};
  args.callback = onControl;
  args.name = "mixer";
  esp_timer_create(&args, &g_timer);
  esp_timer_start_periodic(g_timer, 1000);
  // Spec 2.6: on core 0 sound comes first.
  if (g_kind == AudioKind::I2S || dacOn()) xTaskCreatePinnedToCore(pcmTask, "audio", 3072, nullptr, 7, nullptr, 0);
  hal::log("[audio] output: %s\n", g_name);
  return ok;
}

const char *audioName() { return g_name; }

}  // namespace arclet::hal
