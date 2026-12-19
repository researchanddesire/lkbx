// NimBLE's host keeps its buffer pools (HCI events, ACL data, the mbuf pool)
// and its attribute and connection tables for as long as Bluetooth is on,
// which on this box is always. NimBLE-Arduino asks for them from internal RAM
// by name: about 12 KB of the RAM that task stacks, TLS and the Wi-Fi and
// Bluetooth drivers cannot do without, held by buffers that are just as well
// off in PSRAM. The host works on them in its own task and in its callers',
// never in an interrupt and never while the flash cache is off.
//
// The build wraps the library's two allocation functions (the --wrap flags in
// platformio.ini's ble_flags), so the requests come here: PSRAM first,
// internal RAM when PSRAM has none. The library's own PSRAM switch
// (CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL) has no way back, and a box whose
// PSRAM failed to start still boots (SPIRAM_IGNORE_NOTFOUND): Bluetooth must
// start there too. The controller's memory is its own and stays internal.
#ifdef ESP_PLATFORM

#include <cstddef>

#include <esp_heap_caps.h>

extern "C" {

void *__wrap_nimble_platform_mem_malloc(size_t size) {
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void *__wrap_nimble_platform_mem_calloc(size_t count, size_t size) {
    return heap_caps_calloc_prefer(count, size, 2,
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                   MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

}  // extern "C"

#endif  // ESP_PLATFORM
