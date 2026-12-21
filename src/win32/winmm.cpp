#include "win32/winmm.hpp"

#include "abi/win32.hpp"

#include <cstdint>
#include <mutex>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {

std::mutex g_periodMutex;
std::unordered_map<std::int32_t, std::uint32_t> g_activePeriods;

}

extern "C" {

std::int32_t timeBeginPeriod_wrap(std::int32_t period)
{
#ifdef _WIN32
    const std::int32_t result = static_cast<std::int32_t>(::timeBeginPeriod(static_cast<UINT>(period)));
    if (result == 0)
    {
        const std::lock_guard lock(g_periodMutex);
        ++g_activePeriods[period];
    }
    return result;
#else
    (void)period;
    return 0;
#endif
}

std::int32_t timeEndPeriod_wrap(std::int32_t period)
{
#ifdef _WIN32
    const std::int32_t result = static_cast<std::int32_t>(::timeEndPeriod(static_cast<UINT>(period)));
    if (result == 0)
    {
        const std::lock_guard lock(g_periodMutex);
        const auto found = g_activePeriods.find(period);
        if (found != g_activePeriods.end() && --found->second == 0)
        {
            g_activePeriods.erase(found);
        }
    }
    return result;
#else
    (void)period;
    return 0;
#endif
}

std::int32_t timeGetDevCaps_wrap(void* timeCaps, std::int32_t size)
{
    if (timeCaps == nullptr || size < static_cast<std::int32_t>(sizeof(nfs::abi::TimeCaps)))
    {
        return 0;
    }

    auto* caps = static_cast<nfs::abi::TimeCaps*>(timeCaps);
#ifdef _WIN32
    TIMECAPS native{};
    const UINT result = ::timeGetDevCaps(&native, sizeof(native));
    if (result == TIMERR_NOERROR)
    {
        caps->periodMin = native.wPeriodMin;
        caps->periodMax = native.wPeriodMax;
    }
    return static_cast<std::int32_t>(result);
#else
    caps->periodMin = 1;
    caps->periodMax = 1000;
    return 0;
#endif
}

}

namespace nfs::win32 {

void shutdownWinMM()
{
    std::unordered_map<std::int32_t, std::uint32_t> periods;
    {
        const std::lock_guard lock(g_periodMutex);
        periods.swap(g_activePeriods);
    }

#ifdef _WIN32
    for (const auto& [period, count] : periods)
    {
        for (std::uint32_t index = 0; index < count; ++index)
        {
            ::timeEndPeriod(static_cast<UINT>(period));
        }
    }
#else
    (void)periods;
#endif
}

}
