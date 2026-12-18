#ifdef LKBX_MEM_DIAG

#include "memoryDiag.h"

#include <cstdio>
#include <cstring>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#ifdef CONFIG_HEAP_TASK_TRACKING
#include <esp_heap_task_info.h>
#endif

#include "constants/LogTags.h"
#include "memoryWatch.h"

#if !defined(RAD_HIL_VARIANT) && !defined(VERSIONDEV)
#error "LKBX_MEM_DIAG is for staging and development bench builds only"
#endif

namespace {
constexpr uint32_t kPeriodMs = 10000;
constexpr size_t kMaxTasks = 56;
constexpr size_t kLineBytes = 200;

// One block from PSRAM, kept for good: the task table is too large for the
// activity log task's stack, and internal RAM is what is being measured.
struct Scratch {
    TaskStatus_t tasks[kMaxTasks];
#ifdef CONFIG_HEAP_TASK_TRACKING
    heap_task_totals_t totals[kMaxTasks];
#endif
    char line[kLineBytes];
    size_t used;
};
Scratch *scratch = nullptr;

void flush(const char *kind) {
    if (scratch->used == 0) return;
    ESP_LOGI(MEMORY_TAG, "Diag %s %s", kind, scratch->line);
    scratch->used = 0;
    scratch->line[0] = '\0';
}

// Entries are joined with ';'. A line that would overflow goes out first.
void add(const char *kind, const char *entry) {
    const size_t length = strlen(entry);
    if (scratch->used + length + 2 > kLineBytes) flush(kind);
    if (length + 2 > kLineBytes) return;
    if (scratch->used > 0) scratch->line[scratch->used++] = ';';
    memcpy(scratch->line + scratch->used, entry, length + 1);
    scratch->used += length;
}

#ifdef CONFIG_HEAP_TASK_TRACKING
const char *nameOf(TaskHandle_t task, UBaseType_t count) {
    // Blocks allocated before the scheduler ran have no task.
    if (task == nullptr) return "boot";
    for (UBaseType_t i = 0; i < count; i++) {
        if (scratch->tasks[i].xHandle == task) return scratch->tasks[i].pcTaskName;
    }
    // Still allocated, but the task that asked has ended.
    return "ended";
}
#endif
}  // namespace

void serviceMemoryDiag() {
    static uint32_t printedMs = 0;
    static bool printed = false;
    const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
    if (printed && static_cast<uint32_t>(now - printedMs) < kPeriodMs) return;
    printed = true;
    printedMs = now;

    if (scratch == nullptr) {
        scratch = static_cast<Scratch *>(heap_caps_malloc_prefer(
            sizeof(Scratch), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
            MALLOC_CAP_DEFAULT));
        if (scratch == nullptr) return;
        scratch->used = 0;
        scratch->line[0] = '\0';
    }

    uint32_t runTotal = 0;
    const UBaseType_t count =
        uxTaskGetSystemState(scratch->tasks, kMaxTasks, &runTotal);
    ESP_LOGI(MEMORY_TAG,
             "Diag M up=%u free=%u largest=%u lowest=%u failed=%u ext=%u "
             "tasks=%u run=%u",
             static_cast<unsigned>(now),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(
                 heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(
                 heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(internalAllocationFailures()),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             static_cast<unsigned>(uxTaskGetNumberOfTasks()),
             static_cast<unsigned>(runTotal));
    // Zero means more tasks than the table holds: say so rather than print
    // a picture with tasks missing.
    if (count == 0) {
        ESP_LOGW(MEMORY_TAG, "Diag T table too small for the tasks running");
        return;
    }

    char entry[56];
    for (UBaseType_t i = 0; i < count; i++) {
        const TaskStatus_t &task = scratch->tasks[i];
        char core[4] = "?";
#if (configTASKLIST_INCLUDE_COREID == 1)
        if (task.xCoreID == tskNO_AFFINITY) {
            strcpy(core, "-");
        } else {
            snprintf(core, sizeof(core), "%d", static_cast<int>(task.xCoreID));
        }
#endif
        snprintf(entry, sizeof(entry), "%s,%s,%u,%u,%u", task.pcTaskName, core,
                 static_cast<unsigned>(task.uxCurrentPriority),
                 static_cast<unsigned>(task.usStackHighWaterMark),
#if (configGENERATE_RUN_TIME_STATS == 1)
                 static_cast<unsigned>(task.ulRunTimeCounter)
#else
                 0u
#endif
        );
        add("T", entry);
    }
    flush("T");

#ifdef CONFIG_HEAP_TASK_TRACKING
    size_t owners = 0;
    heap_task_info_params_t params = {};
    params.caps[0] = MALLOC_CAP_INTERNAL;
    params.mask[0] = MALLOC_CAP_INTERNAL;
    params.caps[1] = MALLOC_CAP_SPIRAM;
    params.mask[1] = MALLOC_CAP_SPIRAM;
    params.totals = scratch->totals;
    params.num_totals = &owners;
    params.max_totals = kMaxTasks;
    heap_caps_get_per_task_info(&params);
    for (size_t i = 0; i < owners; i++) {
        const heap_task_totals_t &total = scratch->totals[i];
        if (total.size[0] == 0) continue;
        snprintf(entry, sizeof(entry), "%s,%u,%u", nameOf(total.task, count),
                 static_cast<unsigned>(total.size[0]),
                 static_cast<unsigned>(total.count[0]));
        add("H", entry);
    }
    flush("H");
#endif
}

#endif  // LKBX_MEM_DIAG
