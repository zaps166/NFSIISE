#include "game/timer.hpp"

#include "abi/guest.hpp"
#include "app/wrapper.hpp"
#include "win32/sync.hpp"
#include "win32/system.hpp"

#include <cstdint>
#include <mutex>

#include <SDL3/SDL.h>

/* The generated game exports these as pointers to the guest's 32-bit cells
 * (the same layout in 32-bit and 64-bit host builds). */
extern void* dword_4DDA70;
extern void* dword_5637CC;
extern void* dword_5637D8;
extern void* dword_4DB1B0;
extern void* dword_5637A0;

namespace {

std::mutex g_timerMutex;
SDL_TimerID g_timerId = 0;

std::uint32_t guestWord(const void* cell)
{
    return cell != nullptr ? *static_cast<const std::uint32_t*>(cell) : 0;
}

void* guestEvent(std::uint32_t handle)
{
    return handle != 0 ? nfsGuestPtr(handle) : nullptr;
}

Uint32 timerCallback(void* userdata, SDL_TimerID timerId, Uint32 interval)
{
    (void)userdata;
    (void)timerId;
    (void)interval;

    const std::lock_guard lock(g_timerMutex);
    if (g_timerId == 0)
    {
        return 0;
    }

    static std::uint32_t accumulator = 0;
    static std::uint32_t remainder = 0;
    std::int32_t delay = 1;

    const std::uint32_t period = guestWord(dword_5637A0);
    if (period == 655360)
    {
        delay = 1;
    }
    else
    {
        const std::uint32_t value = (remainder + period) >> 16;
        remainder = static_cast<std::uint16_t>(remainder + period);
        accumulator += value;

        delay = static_cast<std::int32_t>(accumulator - static_cast<std::uint32_t>(GetTicks_wrap()) - 1);
        if (delay < 1)
        {
            if (delay < -1000)
            {
                accumulator = static_cast<std::uint32_t>(GetTicks_wrap()) + 1;
            }
            delay = 1;
        }
    }

    const std::uint32_t timerEvent = guestWord(dword_5637CC);
    if (timerEvent != 0)
    {
        SetEvent_wrap(guestEvent(timerEvent));
    }
    const std::uint32_t wakeEvent = guestWord(dword_5637D8);
    if (wakeEvent != 0 && guestWord(dword_4DB1B0) == 0)
    {
        SetEvent_wrap(guestEvent(wakeEvent));
    }
    const std::uint32_t gameEvent = guestWord(dword_4DDA70);
    if (gameEvent != 0)
    {
        SetEvent_wrap(guestEvent(gameEvent));
    }

    return static_cast<Uint32>(delay);
}

std::int32_t stopTimerInternal(bool wake)
{
    SDL_TimerID timerId = 0;
    {
        const std::lock_guard lock(g_timerMutex);
        timerId = g_timerId;
        g_timerId = 0;
    }
    if (timerId != 0)
    {
        SDL_RemoveTimer(timerId);
    }

    if (wake)
    {
        const std::uint32_t wakeEvent = guestWord(dword_5637D8);
        if (wakeEvent != 0)
        {
            SetEvent_wrap(guestEvent(wakeEvent));
        }
    }
    return 0;
}

}

extern "C" {

std::int32_t startTimer()
{
    const std::lock_guard lock(g_timerMutex);
    if (nfs::app::shuttingDown())
    {
        return 0;
    }

    if (g_timerId == 0)
    {
        g_timerId = SDL_AddTimer(1, timerCallback, nullptr);
    }
    return 0;
}

std::int32_t stopTimer()
{
    return stopTimerInternal(true);
}

}

namespace nfs::game {

void shutdownTimer()
{
    stopTimerInternal(false);
}

}
