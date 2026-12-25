#include "win32/sync.hpp"

#include "abi/handle.hpp"
#include "app/wrapper.hpp"
#include "win32/error.hpp"
#include "win32/user32.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <semaphore>
#include <thread>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include <pthread.h>
#endif

using namespace std::chrono_literals;

namespace {

struct EventHandle
{
    bool manualReset;
    bool signaled;
};

struct ThreadHandle
{
    explicit ThreadHandle(bool startImmediately)
        : start(static_cast<std::ptrdiff_t>(startImmediately ? 1 : 0))
    {
    }

    std::binary_semaphore start;
};

std::mutex g_eventMutex;
std::condition_variable g_eventCondition;

std::atomic<std::uint32_t> g_nextThreadId{1};
thread_local std::uint32_t g_threadId = 0;

std::uint32_t currentThreadId()
{
    if (g_threadId == 0)
    {
        g_threadId = g_nextThreadId.fetch_add(1, std::memory_order_relaxed);
    }
    return g_threadId;
}

bool signalEvent(void* token)
{
    const auto event = nfs::abi::HandleTable::acquireAs<EventHandle>(token, nfs::abi::HandleType::Event);
    if (!event)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return false;
    }

    {
        const std::lock_guard lock(g_eventMutex);
        event->signaled = true;
    }
    g_eventCondition.notify_all();
    return true;
}

}

extern "C" {

std::int32_t CloseHandle_wrap(void* handle)
{
    if (!nfs::abi::HandleTable::release(handle))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

void* CreateEventA_wrap(void* attributes, std::int32_t manualReset, std::int32_t initialState, void* name)
{
    (void)attributes;
    (void)name;

    auto event = std::make_shared<EventHandle>();
    event->manualReset = manualReset != 0;
    event->signaled = initialState != 0;

    void* token = nfs::abi::HandleTable::publish(nfs::abi::HandleType::Event, event);
    if (token == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return token;
}

std::int32_t SetEvent_wrap(void* event)
{
    if (!signalEvent(event))
    {
        return 0;
    }
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

std::int32_t WaitForMultipleObjects_wrap(std::int32_t count, void* events, std::int32_t waitAll, std::int32_t milliseconds)
{
    if (count <= 0 || count > 64 || events == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return static_cast<std::int32_t>(nfs::abi::WAIT_FAILED);
    }

    auto** handles = static_cast<void**>(events);
    std::vector<std::shared_ptr<EventHandle>> objects;
    objects.reserve(static_cast<std::size_t>(count));

    for (std::int32_t index = 0; index < count; ++index)
    {
        auto event = nfs::abi::HandleTable::acquireAs<EventHandle>(handles[index], nfs::abi::HandleType::Event);
        if (!event)
        {
            nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
            return static_cast<std::int32_t>(nfs::abi::WAIT_FAILED);
        }
        objects.push_back(std::move(event));
    }

    const bool waitForAll = waitAll != 0;
    auto satisfied = [&]() {
        if (waitForAll)
        {
            for (const auto& event : objects)
            {
                if (!event->signaled)
                {
                    return false;
                }
            }
            return true;
        }

        for (const auto& event : objects)
        {
            if (event->signaled)
            {
                return true;
            }
        }
        return false;
    };

    std::unique_lock lock(g_eventMutex);
    const std::uint32_t timeout = static_cast<std::uint32_t>(milliseconds);
#ifdef __APPLE__
    const bool pumpOnMainThread = pthread_main_np() != 0;
#else
    constexpr bool pumpOnMainThread = false;
#endif
    if (timeout == nfs::abi::INFINITE)
    {
        if (!pumpOnMainThread)
        {
            g_eventCondition.wait(lock, satisfied);
        }
        else
        {
            while (!satisfied())
            {
                g_eventCondition.wait_for(lock, 1ms);
                if (satisfied())
                {
                    break;
                }
                lock.unlock();
                nfs::app::pumpMainThread();
                lock.lock();
            }
        }
    }
    else if (timeout == 0)
    {
        if (!satisfied())
        {
            return static_cast<std::int32_t>(nfs::abi::WAIT_TIMEOUT);
        }
    }
    else
    {
        if (!pumpOnMainThread)
        {
            if (!g_eventCondition.wait_for(lock, std::chrono::milliseconds(timeout), satisfied))
            {
                return static_cast<std::int32_t>(nfs::abi::WAIT_TIMEOUT);
            }
        }
        else
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout);
            while (!satisfied())
            {
                const auto now = std::chrono::steady_clock::now();
                if (now >= deadline)
                {
                    return static_cast<std::int32_t>(nfs::abi::WAIT_TIMEOUT);
                }
                const auto remaining = deadline - now;
                const auto slice = remaining < 1ms ? remaining : 1ms;
                g_eventCondition.wait_for(lock, slice);
                if (satisfied())
                {
                    break;
                }
                lock.unlock();
                nfs::app::pumpMainThread();
                lock.lock();
            }
        }
    }

    std::int32_t result = 0;
    if (!waitForAll)
    {
        for (std::int32_t index = 0; index < count; ++index)
        {
            if (objects[static_cast<std::size_t>(index)]->signaled)
            {
                result = index;
                break;
            }
        }
    }

    for (auto& event : objects)
    {
        if (!event->manualReset && event->signaled)
        {
            event->signaled = false;
        }
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return result;
}

void* CreateThread_wrap(void* attributes, std::int32_t stackSize, void* startAddress, void* parameter, std::int32_t creationFlags, void* threadId)
{
    (void)attributes;
    (void)stackSize;

    if (startAddress == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return nullptr;
    }

    using ThreadStart = std::uint32_t (*)(void*);
    auto start = reinterpret_cast<ThreadStart>(startAddress);
    auto thread = std::make_shared<ThreadHandle>((creationFlags & 0x4) == 0);
    const std::uint32_t id = g_nextThreadId.fetch_add(1, std::memory_order_relaxed);

    void* token = nfs::abi::HandleTable::publish(nfs::abi::HandleType::Thread, thread);
    if (token == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }

    try
    {
        std::thread worker([thread, start, parameter]() {
            thread->start.acquire();
            start(parameter);
        });
        worker.detach();
    }
    catch (...)
    {
        nfs::abi::HandleTable::release(token);
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }

    if (threadId != nullptr)
    {
        *static_cast<std::uint32_t*>(threadId) = id;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return token;
}

std::int32_t ResumeThread_wrap(void* thread)
{
    auto handle = nfs::abi::HandleTable::acquireAs<ThreadHandle>(thread, nfs::abi::HandleType::Thread);
    if (!handle)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return static_cast<std::int32_t>(nfs::abi::WAIT_FAILED);
    }

    handle->start.release();
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 0;
}

std::int32_t SetThreadPriority_wrap(void* thread, std::int32_t priority)
{
    (void)priority;
    if (!nfs::abi::HandleTable::valid(thread, nfs::abi::HandleType::Thread))
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }
    return 1;
}

std::int32_t GetCurrentThreadId_wrap()
{
    return static_cast<std::int32_t>(currentThreadId());
}

void* GetCurrentThread_wrap()
{
    return nullptr;
}

std::int32_t TerminateThread_wrap(void* thread, std::int32_t exitCode)
{
    (void)thread;
    (void)exitCode;
    nfs::win32::setLastError(nfs::abi::ERROR_NOT_SUPPORTED);
    return 0;
}

std::int32_t InitializeCriticalSection_wrap(void* criticalSection)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_PARAMETER);
        return 0;
    }

    auto* mutex = new (std::nothrow) std::recursive_timed_mutex();
    if (mutex == nullptr)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_NOT_ENOUGH_MEMORY);
        return 0;
    }

    section->mutex = nfsGuestAddr(mutex);
    nfs::win32::setLastError(nfs::abi::ERROR_SUCCESS);
    return 1;
}

std::int32_t EnterCriticalSection_wrap(void* criticalSection)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr || section->mutex == 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    auto* mutex = static_cast<std::recursive_timed_mutex*>(nfsGuestPtr(section->mutex));
    mutex->lock();
    return 1;
}

std::int32_t LeaveCriticalSection_wrap(void* criticalSection)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr || section->mutex == 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    auto* mutex = static_cast<std::recursive_timed_mutex*>(nfsGuestPtr(section->mutex));
    mutex->unlock();
#ifdef __ANDROID__
    /* Modal waits poll the game's internal input queue under this lock without
     * rendering; pump SDL events on the game thread after releasing it. */
    nfs::win32::pumpEvents(true);
#endif
    return 1;
}

std::int32_t TryEnterCriticalSection_wrap(void* criticalSection)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr || section->mutex == 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    auto* mutex = static_cast<std::recursive_timed_mutex*>(nfsGuestPtr(section->mutex));
    return mutex->try_lock() ? 1 : 0;
}

std::int32_t TryEnterCriticalSectionFor_wrap(void* criticalSection, std::int32_t milliseconds)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr || section->mutex == 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    auto* mutex = static_cast<std::recursive_timed_mutex*>(nfsGuestPtr(section->mutex));
    return mutex->try_lock_for(std::chrono::milliseconds(milliseconds)) ? 1 : 0;
}

std::int32_t DeleteCriticalSection_wrap(void* criticalSection)
{
    auto* section = static_cast<nfs::abi::CriticalSection*>(criticalSection);
    if (section == nullptr || section->mutex == 0)
    {
        nfs::win32::setLastError(nfs::abi::ERROR_INVALID_HANDLE);
        return 0;
    }

    auto* mutex = static_cast<std::recursive_timed_mutex*>(nfsGuestPtr(section->mutex));
#if NFS_WRAPPER_GUEST64
    const std::uint32_t handle = section->mutex;
#endif
    delete mutex;
    section->mutex = 0;
#if NFS_WRAPPER_GUEST64
    nfsGuestFree(handle);
#endif
    return 1;
}

std::int32_t ExitProcess_wrap(std::int32_t exitCode)
{
    nfs::app::exitProcess(exitCode);
}

std::int32_t DuplicateHandle_wrap(void* sourceProcess, void* sourceHandle, void* targetProcess, void* targetHandle, std::int32_t desiredAccess, std::int32_t inheritHandle, std::int32_t options)
{
    (void)sourceProcess;
    (void)sourceHandle;
    (void)targetProcess;
    (void)desiredAccess;
    (void)inheritHandle;
    (void)options;

    if (targetHandle != nullptr)
    {
        *static_cast<std::uint32_t*>(targetHandle) = 0;
    }

    nfs::win32::setLastError(nfs::abi::ERROR_NOT_SUPPORTED);
    return 0;
}

void* GetCurrentProcess_wrap()
{
    return nullptr;
}

void* GetModuleHandleA_wrap(void* moduleName)
{
    (void)moduleName;
    return nullptr;
}

std::int32_t GetLastError_wrap()
{
    return static_cast<std::int32_t>(nfs::win32::lastError());
}

}
