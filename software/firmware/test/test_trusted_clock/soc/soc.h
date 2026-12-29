#pragma once
#include <cstdint>
// Stands for the RTC memory, which keeps what it holds through a restart.
alignas(8) inline unsigned char rtcMemory[64];
#define SOC_RTC_DATA_HIGH (reinterpret_cast<uintptr_t>(rtcMemory) + sizeof(rtcMemory))
