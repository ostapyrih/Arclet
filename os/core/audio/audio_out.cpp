#include "audio/audio_out.h"

#include <Arduino.h>
#include <driver/dac_continuous.h>
#include <driver/i2s_std.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "engine/mixer.h"

namespace arclet::audio {

namespace mixer = engine::mixer;

namespace {
AudioKind g_kind = AudioKind::NONE;
int8_t g_pin = -1;
uint32_t g_piezo_hz = 0;
esp_timer_handle_t g_timer = nullptr;
i2s_chan_handle_t g_i2s = nullptr;
dac_continuous_handle_t g_dac = nullptr;
const char *g_name = "none";

// 1 kHz: note lengths, sequences and music rows; the piezo follows channel 0.
void onControl(void *) {
  mixer::control(millis());
  if (g_kind == AudioKind::PIEZO_LEDC) {
    const auto v = mixer::channel0();
    const uint32_t hz = (v.on && v.volume) ? v.hz : 0;
    if (hz != g_piezo_hz) {
      g_piezo_hz = hz;
      ledcWriteTone(g_pin, hz);
    }
  }
}

// PCM outputs: render and block on the DMA queue (that is the pacing).
void pcmTask(void *) {
  constexpr int kN = 256;
  static int16_t pcm[kN];
  static int16_t stereo[kN * 2];
  static uint8_t dac8[kN];
  for (;;) {
    mixer::render(pcm, kN);
    size_t written = 0;
    if (g_i2s) {
      for (int i = 0; i < kN; i++) stereo[2 * i] = stereo[2 * i + 1] = pcm[i];
      i2s_channel_write(g_i2s, stereo, sizeof stereo, &written, portMAX_DELAY);
    } else if (g_dac) {
      for (int i = 0; i < kN; i++) dac8[i] = uint8_t((pcm[i] >> 8) + 128);
      dac_continuous_write(g_dac, dac8, sizeof dac8, &written, -1);
    }
  }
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
}
}  // namespace

bool begin(const HardwareProfile &hw) {
  const AudioOutput &o = hw.audio;
  bool ok = true;
  switch (o.kind) {
    case AudioKind::NONE: break;
    case AudioKind::PIEZO_LEDC:
      ok = o.pin >= 0 && ledcAttach(o.pin, 1000, 10);
      if (ok) { ledcWriteTone(o.pin, 0); g_pin = o.pin; g_name = "piezo"; }
      break;
    case AudioKind::DAC_INTERNAL: ok = beginDac(o); if (ok) g_name = "DAC"; break;
    case AudioKind::I2S: ok = beginI2s(o); if (ok) g_name = "I2S"; break;
  }
  g_kind = ok ? o.kind : AudioKind::NONE;
  if (!ok) Serial.println("[audio] output failed to start, sound is off");

  esp_timer_create_args_t args = {};
  args.callback = onControl;
  args.name = "mixer";
  esp_timer_create(&args, &g_timer);
  esp_timer_start_periodic(g_timer, 1000);
  // Spec 2.6: on core 0 sound comes first.
  if (g_i2s || g_dac) xTaskCreatePinnedToCore(pcmTask, "audio", 3072, nullptr, 7, nullptr, 0);
  Serial.printf("[audio] output: %s\n", g_name);
  return ok;
}

void setVolume(uint8_t v) { mixer::setVolume(v); }
const char *outputName() { return g_name; }

}  // namespace arclet::audio
