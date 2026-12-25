#include "win32/system.hpp"

#include "abi/win32.hpp"
#include "win32/error.hpp"
#include "win32/user32.hpp"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

std::uint32_t pageSize()
{
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    return static_cast<std::uint32_t>(info.dwPageSize);
#else
    const long value = sysconf(_SC_PAGESIZE);
    return value > 0 ? static_cast<std::uint32_t>(value) : 4096u;
#endif
}

}

extern "C" {

std::int32_t GetSystemInfo_wrap(void* systemInfo)
{
    auto* info = static_cast<nfs::abi::SystemInfo*>(systemInfo);
    if (info == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::memset(info, 0, sizeof(*info));
    info->pageSize = pageSize();
    info->minimumApplicationAddress = 0x00010000u;
    info->maximumApplicationAddress = 0x7FFFFFFFu;
    info->activeProcessorMask = 1;
    const unsigned int processors = std::thread::hardware_concurrency();
    info->numberOfProcessors = processors == 0 ? 1 : processors;
    info->allocationGranularity = 0x00010000u;
    return 1;
}

std::int32_t GlobalMemoryStatus_wrap(void* memoryStatus)
{
    auto* status = static_cast<nfs::abi::MemoryStatus*>(memoryStatus);
    if (status == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    std::memset(status, 0, sizeof(*status));
    status->length = sizeof(*status);
    status->totalPhys = 0x7FFFFFFFu;
    status->availPhys = 0x7FFFFFFFu;
    status->totalPageFile = 0x7FFFFFFFu;
    status->availPageFile = 0x7FFFFFFFu;
    status->totalVirtual = 0x7FFFFFFFu;
    status->availVirtual = 0x7FFFFFFFu;
    return 1;
}

std::int32_t GetTicks_wrap()
{
    static const auto start = std::chrono::steady_clock::now();
    return static_cast<std::int32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}

std::int32_t Delay_wrap(std::int32_t milliseconds)
{
#ifdef __ANDROID__
    nfs::win32::pumpEvents();
#endif
    if (milliseconds > 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    }
    return 0;
}

}
