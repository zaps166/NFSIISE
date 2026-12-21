#pragma once

#include <cstdint>

extern "C" {

std::int32_t timeBeginPeriod_wrap(std::int32_t period);
std::int32_t timeEndPeriod_wrap(std::int32_t period);
std::int32_t timeGetDevCaps_wrap(void* timeCaps, std::int32_t size);

}

namespace nfs::win32 {

/* Matches any outstanding timeBeginPeriod_wrap() calls; called on shutdown. */
void shutdownWinMM();

}
