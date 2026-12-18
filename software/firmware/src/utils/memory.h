#ifndef LOCKBOX_MEMORY_H
#define LOCKBOX_MEMORY_H

#include <Esp.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "constants/LogTags.h"
#include "esp_log.h"
#include "tasks/TaskParams.h"

inline void printMemoryDiagnostics(const char* src) {
    ESP_LOGD(MEMORY_TAG, "ESP32 Memory Diagnostics: %s", src);
    ESP_LOGD(MEMORY_TAG, "-------------------------");
    ESP_LOGD(MEMORY_TAG, "Total heap size: %d bytes", ESP.getHeapSize());
    ESP_LOGD(MEMORY_TAG, "Free heap: %d bytes", ESP.getFreeHeap());
    ESP_LOGD(MEMORY_TAG, "Minimum free heap ever: %d bytes", ESP.getMinFreeHeap());
    ESP_LOGD(MEMORY_TAG, "Max allocatable block: %d bytes", ESP.getMaxAllocHeap());
    ESP_LOGD(MEMORY_TAG, "Total PSRAM: %d bytes", ESP.getPsramSize());
    ESP_LOGD(MEMORY_TAG, "Free PSRAM: %d bytes", ESP.getFreePsram());

    multi_heap_info_t info;
    heap_caps_get_info(&info, MALLOC_CAP_INTERNAL);
    ESP_LOGD(MEMORY_TAG, "Internal RAM:");
    ESP_LOGD(MEMORY_TAG, "Total size: %d bytes", info.total_free_bytes + info.total_allocated_bytes);
    ESP_LOGD(MEMORY_TAG, "Free: %d bytes", info.total_free_bytes);
    ESP_LOGD(MEMORY_TAG, "Allocated: %d bytes", info.total_allocated_bytes);
    ESP_LOGD(MEMORY_TAG, "Minimum free ever: %d bytes", info.minimum_free_bytes);

    uint32_t flashChipSize = spi_flash_get_chip_size();
    ESP_LOGD(MEMORY_TAG, "Flash Chip Information:");
    ESP_LOGD(MEMORY_TAG, "Flash Chip Size: %d bytes", flashChipSize);

    ESP_LOGD(MEMORY_TAG, "-------------------------");
}

inline void printMemoryDiagnostics(String src) {
    printMemoryDiagnostics(src.c_str());
}

#endif  // LOCKBOX_MEMORY_H
