#pragma once

#include <cstdint>

extern "C" {

std::int32_t Delay_wrap(std::int32_t milliseconds);
std::int32_t GetSystemInfo_wrap(void* systemInfo);
std::int32_t GetTicks_wrap();
std::int32_t GlobalMemoryStatus_wrap(void* memoryStatus);

}
