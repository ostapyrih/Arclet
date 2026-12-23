// HAL for ESP32 and ESP32-S3 (ESP-IDF): time, chip, console, memory, tasks.
#include <driver/uart.h>
#include <esp_attr.h>
#include <esp_chip_info.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_ipc.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_rom_serial_output.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <soc/soc.h>
#include <stdarg.h>
#include <string.h>

#if defined(ARCLET_BOARD_KODECK_V05) && !defined(ARCLET_STUDIO_QEMU)
#define ARCLET_CONSOLE_USB_JTAG
#include <driver/usb_serial_jtag.h>
#endif

#include "hal/console.h"
#include "hal/hal.h"
#ifdef ARCLET_STUDIO_S3
#include <algorithm>

#include "port/esp32/studio_peripherals.h"
#endif

namespace arclet::hal {

uint32_t millis() { return uint32_t(esp_timer_get_time() / 1000); }
uint32_t micros() { return uint32_t(esp_timer_get_time()); }
uint64_t micros64() { return uint64_t(esp_timer_get_time()); }
void delayMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) ? pdMS_TO_TICKS(ms) : 1); }
uint32_t random32() { return esp_random(); }

static bool console_on = false;
bool consoleEnabled() { return console_on; }

static int serialRead(uint8_t *data, size_t len, TickType_t timeout) {
#ifdef ARCLET_CONSOLE_USB_JTAG
  return usb_serial_jtag_read_bytes(data, len, timeout);
#else
  return uart_read_bytes(UART_NUM_0, data, len, timeout);
#endif
}

// ESP-IDF's own messages take the way of ours: written past the driver they
// broke lines in two, and Studio refused the upload of a game.
static int systemLog(const char *fmt, va_list args) {
  logV(fmt, args);
  return 0;
}

static void consoleReady() {
  esp_log_set_vprintf(systemLog);
  log("[dev] ready\n");
}

// Studio and the CLI tell this apart from a board that does not answer.
static void consoleRefuse() {
  log("[dev] off: turn developer mode on in Settings > About\n");
#ifdef ARCLET_CONSOLE_USB_JTAG
  usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(200));
#else
  uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(200));
  uart_driver_delete(UART_NUM_0);
#endif
  console_on = false;
}

void consoleBoot(bool allowed) {
#ifdef ARCLET_STUDIO_QEMU
  // Studio owns this virtual UART. Boot directly in developer mode rather
  // than buffering host key presses during the S3's PSRAM initialisation.
  console_on = uart_driver_install(UART_NUM_0, 512, 0, 0, nullptr, 0) == ESP_OK;
  if (console_on && !allowed) log("[dev] off\n");
  else if (console_on) consoleReady();
#else
#ifdef ARCLET_CONSOLE_USB_JTAG
  usb_serial_jtag_driver_config_t config = {1024, 4096};
  if (usb_serial_jtag_driver_install(&config) != ESP_OK) {
    esp_log_level_set("*", ESP_LOG_NONE);
    return;
  }
#endif
  constexpr char flag[] = "--arclet-dev\n";
  size_t matched = 0;
  const uint32_t start = millis();
  while (millis() - start < 700) {
    uint8_t c;
#ifdef ARCLET_CONSOLE_USB_JTAG
    const bool received = serialRead(&c, 1, 0) == 1;
#else
    const bool received = esp_rom_output_rx_one_char(&c) == 0;
#endif
    if (!received) {
      delayMs(5);
      continue;
    }
    if (c == '\r') continue;
    matched = c == flag[matched] ? matched + 1 : size_t(c == '-');
    if (matched == sizeof(flag) - 1) {
#ifdef ARCLET_CONSOLE_USB_JTAG
      console_on = true;
#else
      // Configure the UART clock before installing the driver so the S3's
      // receive timeout delivers short commands without a full FIFO.
      uart_config_t config{};
      config.baud_rate = CONFIG_ESP_CONSOLE_UART_BAUDRATE;
      config.data_bits = UART_DATA_8_BITS;
      config.parity = UART_PARITY_DISABLE;
      config.stop_bits = UART_STOP_BITS_1;
      config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
      config.source_clk = UART_SCLK_DEFAULT;
      console_on = uart_param_config(UART_NUM_0, &config) == ESP_OK &&
                   uart_driver_install(UART_NUM_0, 512, 0, 0, nullptr, 0) == ESP_OK;
      if (console_on) {
        // Leave enough FIFO space for incoming upload bytes while the CPU is busy.
        uart_set_rx_full_threshold(UART_NUM_0, 32);
      }
#endif
      if (console_on && allowed) consoleReady();
      else if (console_on) consoleRefuse();
      break;
    }
  }
#ifdef ARCLET_CONSOLE_USB_JTAG
  if (!console_on) usb_serial_jtag_driver_uninstall();
#endif
#endif
  if (!console_on) esp_log_level_set("*", ESP_LOG_NONE);
}

void log(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  logV(fmt, ap);
  va_end(ap);
}

void logV(const char *fmt, va_list args) {
  if (!console_on) return;
  char buf[256];
  const int n = vsnprintf(buf, sizeof buf, fmt, args);
  if (n <= 0) return;
  const size_t len = size_t(n) < sizeof buf ? size_t(n) : sizeof buf - 1;
  if (len < size_t(n)) buf[len - 1] = '\n';
#ifdef ARCLET_CONSOLE_USB_JTAG
  usb_serial_jtag_write_bytes(buf, len, pdMS_TO_TICKS(20));
#else
  uart_write_bytes(UART_NUM_0, buf, len);
#endif
}

int consoleRead() {
  uint8_t c;
  return console_on && serialRead(&c, 1, 0) == 1 ? c : -1;
}

bool consoleReadExact(uint8_t *data, size_t len) {
  while (len) {
    const int got = serialRead(data, len, pdMS_TO_TICKS(5000));
    if (got <= 0) return false;
    data += got;
    len -= size_t(got);
  }
  return true;
}

int consoleCommand() {
#if defined(ARCLET_BOARD_HELTEC_V3)
  // On gamepad-first Heltec boards, unsolicited UART RX must not act as a
  // button or launch a game. Consume only commands introduced by "arc:".
  static constexpr char prefix[] = "arc:";
  static size_t matched = 0;
  for (int c; (c = consoleRead()) >= 0;) {
    if (matched == sizeof(prefix) - 1) {
      matched = 0;
      return c;
    }
    matched = c == prefix[matched] ? matched + 1 : size_t(c == prefix[0]);
  }
  return -1;
#else
  if (!console_on) return -1;
  return nextCommand([](bool wait) {
    uint8_t c;
    return serialRead(&c, 1, wait ? pdMS_TO_TICKS(20) : 0) == 1 ? int(c) : -1;
  });
#endif
}

Arch arch() {
#if CONFIG_IDF_TARGET_ESP32S3
  return kArchXtensaEsp32s3;
#else
  return kArchXtensaEsp32;
#endif
}

const char *chipName() {
#if CONFIG_IDF_TARGET_ESP32S3
  return "ESP32-S3";
#else
  return "ESP32";
#endif
}

uint32_t flashSize() {
  uint32_t size = 0;
  esp_flash_get_size(nullptr, &size);
  return size;
}

void reboot() { esp_restart(); }

// ---- memory
// ESP32: code goes to the IRAM heap (32-bit stores only). ESP32-S3: IRAM and DRAM
// are one SRAM seen at two addresses; heap_caps returns the instruction-bus
// address, and writes go through the data-bus alias on hardware.
// QEMU's S3 maps separate IRAM and DRAM, so write directly to its IRAM.
#if CONFIG_IDF_TARGET_ESP32S3 && !defined(ARCLET_STUDIO_QEMU)
static inline uint32_t *dataAlias(const void *iram) {
  return reinterpret_cast<uint32_t *>(reinterpret_cast<uintptr_t>(iram) - SOC_I_D_OFFSET);
}
#else
static inline uint32_t *dataAlias(const void *iram) { return reinterpret_cast<uint32_t *>(const_cast<void *>(iram)); }
#endif

#ifdef ARCLET_STUDIO_S3
// The virtual Mono runs on an S3 with PSRAM; a real one is an ESP32 without it. Games get what
// a real Mono leaves in the launcher with Wi-Fi and Arclet Network connected: 66-68 KB of DRAM,
// 55 KB in one block (PLAN.md, Phase 5). There code has its own RAM, so here it is given back.
constexpr uint32_t kMonoHidden = 270600 - 67000, kMonoFragments = 12000;
struct CodeBlock { void *at; uint32_t bytes; };
static CodeBlock g_code[4];  // the heap cannot tell the size of a block in executable RAM
static uint32_t codeBytes() {
  uint32_t n = 0;
  for (const CodeBlock &c : g_code) n += c.bytes;
  return n;
}
static void noteCode(void *from, void *to, uint32_t bytes) {
  for (CodeBlock &c : g_code)
    if (c.at == from) {
      c = {to, bytes};
      return;
    }
}
static bool smallMemory() { return studio::profile() == studio::Profile::Mono; }
#endif

void *allocExec(size_t bytes) {
  void *p = heap_caps_malloc((bytes + 3) & ~size_t(3), MALLOC_CAP_EXEC | MALLOC_CAP_32BIT);
#ifdef ARCLET_STUDIO_S3
  if (p) noteCode(nullptr, p, bytes);
#endif
  return p;
}

void writeExec(void *dst, const void *src, size_t bytes) {
  uint32_t *d = dataAlias(dst);
  const uint8_t *s = static_cast<const uint8_t *>(src);
  for (size_t i = 0; i < bytes / 4; i++) {
    uint32_t w;
    memcpy(&w, s + i * 4, 4);
    d[i] = w;
  }
}

uint32_t readExecWord(const void *at) { return *dataAlias(at); }

void freeExec(void *p) {
#ifdef ARCLET_STUDIO_S3
  if (p) noteCode(p, nullptr, 0);
#endif
  heap_caps_free(p);
}
void *allocData(size_t bytes) {
#ifdef ARCLET_STUDIO_S3
  if (smallMemory() && bytes > memInfo().data_largest) return nullptr;
#endif
  return heap_caps_malloc(bytes, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
}
void *allocExternal(size_t bytes) {
#ifdef ARCLET_STUDIO_S3
  if (smallMemory()) return nullptr;
#endif
  return heap_caps_malloc(bytes, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
}
uint32_t largestExternal() {
#ifdef ARCLET_STUDIO_S3
  if (smallMemory()) return 0;
#endif
  return heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
}
void *allocDma(size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_DMA); }
void freeMem(void *p) { heap_caps_free(p); }

#ifdef ARCLET_STUDIO_QEMU
void runtimeMemory(const char *stage) {
  constexpr unsigned dma = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL;
  const auto m = memInfo();
  log("[probe] %s exec=%u/%u dram=%u/%u dma=%u/%u psram=%u/%u loop_stack=%u\n",
      stage, unsigned(m.exec_free), unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_EXEC)),
      unsigned(m.data_free), unsigned(m.data_largest), unsigned(heap_caps_get_free_size(dma)),
      unsigned(heap_caps_get_largest_free_block(dma)), unsigned(m.psram_free), unsigned(largestExternal()),
      unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
#endif
MemInfo memInfo() {
  MemInfo m{uint32_t(heap_caps_get_free_size(MALLOC_CAP_EXEC)), uint32_t(heap_caps_get_free_size(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)),
          uint32_t(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL)),
          uint32_t(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
          uint32_t(heap_caps_get_total_size(MALLOC_CAP_SPIRAM))};
#ifdef ARCLET_STUDIO_S3
  if (smallMemory()) {
    const uint32_t free = m.data_free + codeBytes();
    m.data_free = free > kMonoHidden ? free - kMonoHidden : 0;
    m.data_largest = std::min(m.data_largest, m.data_free > kMonoFragments ? m.data_free - kMonoFragments : 0);
    m.psram_free = m.psram_total = 0;
  }
#endif
  return m;
}

// ---- tasks
Task *taskSpawn(const char *name, TaskFn fn, void *arg, uint32_t stack_bytes, int prio, int core) {
  TaskHandle_t t = nullptr;
#if CONFIG_FREERTOS_UNICORE
  core = 0;
#endif
  if (xTaskCreatePinnedToCore(fn, name, stack_bytes, arg, prio, &t, core) != pdPASS) return nullptr;
  return reinterpret_cast<Task *>(t);
}
void taskSuspend(Task *t) { vTaskSuspend(reinterpret_cast<TaskHandle_t>(t)); }
void taskResume(Task *t) { vTaskResume(reinterpret_cast<TaskHandle_t>(t)); }
void taskDelete(Task *t) { vTaskDelete(reinterpret_cast<TaskHandle_t>(t)); }
void taskSuspendSelf() { vTaskSuspend(nullptr); }
bool taskCallOnGameCore(TaskFn fn, void *arg) {
#if !CONFIG_FREERTOS_UNICORE
  if (xPortGetCoreID() != kCoreGame)
    return esp_ipc_call_blocking(kCoreGame, fn, arg) == ESP_OK;
#endif
  fn(arg);
  return true;
}
int taskSelfPriority() { return int(uxTaskPriorityGet(nullptr)); }
void taskSetSelfPriority(int prio) { vTaskPrioritySet(nullptr, prio); }
uint32_t taskStackFree(Task *t) { return uxTaskGetStackHighWaterMark(reinterpret_cast<TaskHandle_t>(t)); }

uint32_t taskPc(Task *t) {
  // Xtensa port: the TCB starts with the saved stack pointer; the exception frame
  // there holds pc at [1].
  const uint32_t *frame = *reinterpret_cast<uint32_t **>(t);
  return frame ? frame[1] : 0;
}

Sem *semBinary(bool given) {
  SemaphoreHandle_t s = xSemaphoreCreateBinary();
  if (given) xSemaphoreGive(s);
  return reinterpret_cast<Sem *>(s);
}
Sem *semCounting(uint32_t max, uint32_t initial) { return reinterpret_cast<Sem *>(xSemaphoreCreateCounting(max, initial)); }
Sem *mutexNew() { return reinterpret_cast<Sem *>(xSemaphoreCreateMutex()); }
bool semTake(Sem *s, uint32_t ms) {
  return xSemaphoreTake(reinterpret_cast<SemaphoreHandle_t>(s), ms == kForever ? portMAX_DELAY : pdMS_TO_TICKS(ms)) == pdTRUE;
}
void semGive(Sem *s) { xSemaphoreGive(reinterpret_cast<SemaphoreHandle_t>(s)); }
void IRAM_ATTR semGiveFromIsr(Sem *s) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(reinterpret_cast<SemaphoreHandle_t>(s), &woken);
  if (woken) portYIELD_FROM_ISR();
}
void semDelete(Sem *s) { vSemaphoreDelete(reinterpret_cast<SemaphoreHandle_t>(s)); }

void timerPeriodic(const char *name, uint32_t period_us, void (*fn)(void *), void *arg) {
  esp_timer_create_args_t args = {};
  args.callback = fn;
  args.arg = arg;
  args.name = name;
  esp_timer_handle_t t = nullptr;
  esp_timer_create(&args, &t);
  esp_timer_start_periodic(t, period_us);
}


}  // namespace arclet::hal
