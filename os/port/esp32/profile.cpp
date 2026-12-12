#include "hal/hal.h"
#include <sdkconfig.h>
#include <stdio.h>
#include <string.h>

#if CONFIG_HEAP_TASK_TRACKING && CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
#include <esp_heap_task_info.h>
#include <esp_heap_trace.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>
#endif

namespace arclet::hal {
#if CONFIG_HEAP_TASK_TRACKING && CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
namespace {
constexpr unsigned kMaxTasks = 40;
struct Counter { UBaseType_t id; uint64_t ticks; };
struct TaskProfile {
  TaskStatus_t tasks[kMaxTasks];
  task_stat_t heaps[kMaxTasks];
  Counter previous[kMaxTasks];
  unsigned count = 0;
  uint64_t last = 0;
  bool tracing = false;
  unsigned heap_revision = 0;
};
// Reserve the snapshot in developer firmware: during a game there may be no
// contiguous block large enough to start the profiler on demand.
TaskProfile task_storage;
TaskProfile *profile;
struct HeapPoint { const char *stage; int bytes; };
constexpr unsigned kHeapPoints = 24;
struct LoopHeap {
  HeapPoint points[kHeapPoints];
  unsigned count = 0, boot_count = 0, revision = 0;
} loop_heap;
portMUX_TYPE loop_heap_lock = portMUX_INITIALIZER_UNLOCKED;
// ESP-IDF retains this pointer even after heap_trace_stop().
heap_trace_record_t records[16];

void snapshot(bool emit) {
  if (!profile) return;
  auto &p = *profile;
  const unsigned count = uxTaskGetSystemState(p.tasks, kMaxTasks, nullptr);
  if (!count) {
    log("[profile] task snapshot unavailable (limit %u)\n", kMaxTasks);
    return;
  }
  const uint64_t now = micros64();
  if (emit) {
    heap_all_tasks_stat_t heaps{};
    heaps.stat_arr = p.heaps;
    heaps.task_count = kMaxTasks;
    if (heap_caps_get_all_task_stat(&heaps) != ESP_OK) heaps.task_count = 0;
    uint64_t tracked = 0;
    for (size_t i = 0; i < heaps.task_count; ++i) tracked += p.heaps[i].overall_current_usage;
    log("[profile] tasks=%u cores=%u tracked_heap=%llu heap_rows=%u%s\n", count, unsigned(portNUM_PROCESSORS),
         (unsigned long long)tracked, unsigned(heaps.task_count), heaps.task_count == kMaxTasks ? " (limit)" : "");
    LoopHeap history;
    portENTER_CRITICAL(&loop_heap_lock);
    history = loop_heap;
    portEXIT_CRITICAL(&loop_heap_lock);
    if (p.heap_revision != history.revision) {
      int previous = 0;
      for (unsigned i = 0; i < history.count; ++i) {
        const auto &point = history.points[i];
        log("[profile] loop_stage=%s delta_bytes=%d loop_heap_at_stage=%d\n",
            point.stage, point.bytes - previous, point.bytes);
        previous = point.bytes;
      }
      p.heap_revision = history.revision;
    }
    for (unsigned i = 0; i < count; ++i) {
      const auto &t = p.tasks[i];
      unsigned j = 0;
      while (j < p.count && p.previous[j].id != t.xTaskNumber) ++j;
      char cpu[20] = "new";
      if (j < p.count && now > p.last) {
        const uint64_t share = (t.ulRunTimeCounter - p.previous[j].ticks) * 1000 / (now - p.last);
        const uint64_t tenths = share / portNUM_PROCESSORS;
        snprintf(cpu, sizeof cpu, "%u.%u%%", unsigned(tenths / 10), unsigned(tenths % 10));
        for (int core = 0; core < portNUM_PROCESSORS; ++core) {
          if (t.xHandle != xTaskGetIdleTaskHandleForCore(core)) continue;
          const unsigned busy = 1000 - unsigned(std::min<uint64_t>(1000, share));
          log("[profile] core=%d busy=%u.%u%%\n", core, busy / 10, busy % 10);
        }
      }
      size_t h = 0;
      while (h < heaps.task_count && p.heaps[h].handle != t.xHandle) ++h;
      // FreeRTOS returns a name pointer into a potentially deleted TCB. The
      // heap tracker snapshot owns a copy, safe to print after either snapshot.
      if (h < heaps.task_count) {
        const auto &m = p.heaps[h];
        if (history.count && !strcmp(m.name, "loop")) {
          log("[profile] loop_since_last_stage=%d last_stage=%s\n",
              int(m.overall_current_usage) - history.points[history.count - 1].bytes,
              history.points[history.count - 1].stage);
        }
        unsigned share = tracked ? unsigned(m.overall_current_usage * 1000ULL / tracked) : 0;
        log("[profile] task=%s id=%u cpu=%s heap=%u heap_share=%u.%u%% peak=%u stack_min_free=%u\n",
            m.name, unsigned(t.xTaskNumber), cpu, unsigned(m.overall_current_usage), share / 10, share % 10,
            unsigned(m.overall_peak_usage), unsigned(t.usStackHighWaterMark));
      } else {
        const char *name = "(untracked)";
        for (int core = 0; core < configNUMBER_OF_CORES; ++core)
          if (t.xHandle == xTaskGetIdleTaskHandleForCore(core)) name = core == 0 ? "IDLE0" : "IDLE1";
        log("[profile] task=%s id=%u cpu=%s heap=untracked stack_min_free=%u\n", name, unsigned(t.xTaskNumber),
            cpu, unsigned(t.usStackHighWaterMark));
      }
    }
  }
  for (unsigned i = 0; i < count; ++i) p.previous[i] = {p.tasks[i].xTaskNumber, p.tasks[i].ulRunTimeCounter};
  p.count = count;
  p.last = now;
}
}  // namespace

#if ARCLET_DEV_MODE
void profileLoopHeap(const char *stage, bool new_launch) {
  heap_single_task_stat_t stat{};
  // A task without any tracked allocations yet has no row (zero at entry).
  const int bytes = heap_caps_get_single_task_stat(&stat, nullptr) == ESP_OK
                        ? int(stat.stat.overall_current_usage) : 0;
  portENTER_CRITICAL(&loop_heap_lock);
  if (new_launch) {
    if (!loop_heap.boot_count) loop_heap.boot_count = loop_heap.count;
    loop_heap.count = loop_heap.boot_count;
  }
  if (loop_heap.count < kHeapPoints) {
    loop_heap.points[loop_heap.count++] = {stage, bytes};
    ++loop_heap.revision;
  }
  portEXIT_CRITICAL(&loop_heap_lock);
}
#endif

void profileTasksBegin() {
  profile = &task_storage;
  profile->count = 0;
  profile->tracing = false;
  profile->heap_revision = 0;
  snapshot(false);
  if (profile && heap_trace_init_standalone(records, 16) == ESP_OK)
    profile->tracing = heap_trace_start(HEAP_TRACE_ALL) == ESP_OK;
}
void profileTasksReport() {
  if (profile && profile->tracing) {
    heap_trace_stop();
    heap_trace_summary_t s{};
    if (heap_trace_summary(&s) == ESP_OK) {
      log("[profile] native allocs=%u frees=%u sampled=%u overflow=%u\n", unsigned(s.total_allocations),
          unsigned(s.total_frees), unsigned(s.count), unsigned(s.has_overflowed));
      for (size_t i = 0; i < s.count; i++) {
        heap_trace_record_t rec{};
        if (heap_trace_get(i, &rec) == ESP_OK)
          log("[profile] native_alloc bytes=%u freed=%u pc=%p,%p,%p,%p\n", unsigned(rec.size), unsigned(rec.freed),
              rec.alloced_by[0], rec.alloced_by[1], rec.alloced_by[2], rec.alloced_by[3]);
      }
    }
  }
  snapshot(true);
  if (profile && profile->tracing) heap_trace_start(HEAP_TRACE_ALL);
}
void profileTasksEnd() {
  if (profile && profile->tracing) heap_trace_stop();
  profile = nullptr;
}
#else
#if ARCLET_DEV_MODE
void profileLoopHeap(const char *, bool) {}
#endif
void profileTasksBegin() {}
void profileTasksReport() {}
void profileTasksEnd() {}
#endif
}  // namespace arclet::hal
