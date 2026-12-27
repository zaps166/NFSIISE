#include "game/audio.hpp"

#include "abi/guest.hpp"
#include "app/wrapper.hpp"
#include "win32/sync.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#include <SDL3/SDL.h>

extern void* audio_game_thread;
extern "C" void wrap_regparm2(void* game, void* function, void* argument0, std::int32_t argument1);
extern "C" void* nfsSoundSection();

namespace {

constexpr std::uint32_t MIX_FRAMES = 256;
constexpr std::uint32_t OUTPUT_RATE = 22050;

using SampleFunction = void (*)(void*, std::uint32_t);
using FadeFunction = void (*)(void*);

std::mutex g_apiMutex;
std::mutex g_mixMutex;
SDL_AudioStream* g_stream = nullptr;
SampleFunction g_getSamples = nullptr;
FadeFunction g_fadeInOut = nullptr;
std::uint8_t* g_mixBuffer = nullptr;
std::uint32_t g_mixPos = MIX_FRAMES;
bool g_fallbackPull = false;
std::atomic<bool> g_active{false};
std::atomic<void*> g_soundSection{nullptr};
std::uint64_t g_skippedMixerBlocks = 0;
constexpr std::int32_t SOUND_LOCK_TIMEOUT_MS = 2;

struct SoundSectionLock
{
    void* section = nullptr;
    bool locked = false;

    ~SoundSectionLock()
    {
        if (locked)
        {
            LeaveCriticalSection_wrap(section);
        }
    }
};

/* Caller holds g_mixMutex. */
void pullInputBlock(bool lockSection)
{
    if (g_mixBuffer == nullptr)
    {
        return;
    }

    std::memset(g_mixBuffer, 0, MIX_FRAMES * 2 * sizeof(std::int16_t));
    if (!g_active.load(std::memory_order_acquire) || nfs::app::shuttingDown() || g_getSamples == nullptr || audio_game_thread == nullptr)
    {
        return;
    }

    bool allowed = true;
    SoundSectionLock lock;
    if (lockSection)
    {
        lock.section = g_soundSection.load(std::memory_order_acquire);
        if (lock.section != nullptr)
        {
            lock.locked = TryEnterCriticalSection_wrap(lock.section) != 0;
            if (!lock.locked && g_active.load(std::memory_order_acquire) && !nfs::app::shuttingDown())
            {
                lock.locked = TryEnterCriticalSectionFor_wrap(lock.section, SOUND_LOCK_TIMEOUT_MS) != 0;
            }
            allowed = lock.locked;
            if (!lock.locked && g_active.load(std::memory_order_acquire) && !nfs::app::shuttingDown())
            {
                ++g_skippedMixerBlocks;
                if (g_skippedMixerBlocks == 1)
                {
                    std::fprintf(stderr, "audio: sound lock busy, muting mixer block\n");
                }
            }
        }
        else
        {
            allowed = false;
        }
    }

    if (allowed && g_active.load(std::memory_order_acquire) && !nfs::app::shuttingDown())
    {
        wrap_regparm2(audio_game_thread, reinterpret_cast<void*>(g_getSamples), g_mixBuffer, static_cast<std::int32_t>(MIX_FRAMES));
    }
}

void SDLCALL audioCallback(void* userdata, SDL_AudioStream* stream, int additionalAmount, int totalAmount)
{
    (void)userdata;
    (void)totalAmount;

    if (additionalAmount <= 0)
    {
        return;
    }

    int framesRemaining = additionalAmount / static_cast<int>(2 * sizeof(std::int16_t));
    if (framesRemaining <= 0)
    {
        return;
    }

    if (!g_active.load(std::memory_order_acquire))
    {
        static constexpr std::int16_t silence[MIX_FRAMES * 2] = {};
        while (framesRemaining > 0)
        {
            const int chunk = std::min(framesRemaining, static_cast<int>(MIX_FRAMES));
            SDL_PutAudioStreamData(stream, silence, chunk * static_cast<int>(2 * sizeof(std::int16_t)));
            framesRemaining -= chunk;
        }
        return;
    }

    /* stop() disables the callback before destroying the stream and freeing
     * g_mixBuffer, so the buffer stays valid while this lock is held. */
    const std::lock_guard mixLock(g_mixMutex);
    while (framesRemaining > 0)
    {
        if (g_mixPos >= MIX_FRAMES)
        {
            pullInputBlock(true);
            g_mixPos = 0;
        }

        const std::uint32_t chunk = std::min(static_cast<std::uint32_t>(framesRemaining), MIX_FRAMES - g_mixPos);
        const auto* samples = reinterpret_cast<const std::int16_t*>(g_mixBuffer) + g_mixPos * 2;
        SDL_PutAudioStreamData(stream, samples, static_cast<int>(chunk * 2 * sizeof(std::int16_t)));
        g_mixPos += chunk;
        framesRemaining -= static_cast<int>(chunk);
    }
}

}

extern "C" {

std::int32_t iSNDdllversion_()
{
    return 0x60002;
}

std::int32_t iSNDdirectsetfunctions_wrap(void* arg0, void* arg1, void* arg2, std::int32_t arg3, void* arg4)
{
    const std::lock_guard apiLock(g_apiMutex);
    if (nfs::app::shuttingDown())
    {
        return 0;
    }

    (void)arg1;
    (void)arg2;
    (void)arg4;

    {
        const std::lock_guard mixLock(g_mixMutex);
        g_getSamples = reinterpret_cast<SampleFunction>(arg0);
    }
    g_fadeInOut = reinterpret_cast<FadeFunction>(nfsGuestFunc(static_cast<std::uint32_t>(arg3)));
    return 0;
}

std::int32_t iSNDdirectcaps_(void* arg0)
{
    (void)arg0;
    return 0x23E0F;
}

std::int32_t iSNDdirectstart_(std::int32_t arg0, void* arg1)
{
    const std::lock_guard apiLock(g_apiMutex);
    if (nfs::app::shuttingDown())
    {
        return 0;
    }

    (void)arg0;
    (void)arg1;

    if (g_active.load(std::memory_order_acquire))
    {
        return 0;
    }

    {
        const std::lock_guard mixLock(g_mixMutex);
        if (g_mixBuffer == nullptr)
        {
            g_mixBuffer = static_cast<std::uint8_t*>(nfsGuestAlloc(MIX_FRAMES * 2 * sizeof(std::int16_t)));
            if (g_mixBuffer == nullptr)
            {
                std::fprintf(stderr, "nfs2se: audio mix buffer allocation failed\n");
                return 0;
            }
        }

        g_skippedMixerBlocks = 0;
        g_mixPos = MIX_FRAMES;
    }

    if (void* section = nfsSoundSection(); section != nullptr)
    {
        g_soundSection.store(section, std::memory_order_release);
    }

    const SDL_AudioSpec inputSpec{SDL_AUDIO_S16, 2, static_cast<int>(OUTPUT_RATE)};
    SDL_AudioStream* stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr, audioCallback, nullptr);
    if (stream != nullptr && !SDL_SetAudioStreamFormat(stream, &inputSpec, nullptr))
    {
        std::fprintf(stderr, "nfs2se: audio format setup failed, running silently: %s\n", SDL_GetError());
        g_active.store(false, std::memory_order_release);
        SDL_SetAudioStreamGetCallback(stream, nullptr, nullptr);
        SDL_DestroyAudioStream(stream);
        stream = nullptr;
        g_fallbackPull = true;
        g_active.store(true, std::memory_order_release);
    }

    if (stream != nullptr)
    {
        SDL_AudioSpec actualInput{};
        SDL_AudioSpec outputSpec{};
        SDL_GetAudioStreamFormat(stream, &actualInput, &outputSpec);

        g_stream = stream;
        g_fallbackPull = false;
        g_active.store(true, std::memory_order_release);
        if (SDL_ResumeAudioStreamDevice(stream))
        {
            std::printf("audio: %d Hz -> %d Hz %s (SDL resampler)\n",
                actualInput.freq, outputSpec.freq, SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?");
        }
        else
        {
            std::fprintf(stderr, "nfs2se: audio resume failed, running silently: %s\n", SDL_GetError());
            g_active.store(false, std::memory_order_release);
            g_fallbackPull = true;
            g_stream = nullptr;
            SDL_SetAudioStreamGetCallback(stream, nullptr, nullptr);
            SDL_DestroyAudioStream(stream);
            g_active.store(true, std::memory_order_release);
        }
    }
    else if (!g_fallbackPull)
    {
        std::fprintf(stderr, "nfs2se: audio device unavailable, running silently: %s\n", SDL_GetError());
        g_fallbackPull = true;
        g_active.store(true, std::memory_order_release);
    }

    return 0;
}

std::int32_t iSNDdirectserve_(void* arg0)
{
    const std::lock_guard apiLock(g_apiMutex);
    if (nfs::app::shuttingDown() || !g_active.load(std::memory_order_acquire))
    {
        return 0;
    }

    if (void* section = nfsSoundSection(); section != nullptr)
    {
        g_soundSection.store(section, std::memory_order_release);
    }

    if (g_fadeInOut != nullptr)
    {
        g_fadeInOut(arg0);
    }

    if (g_fallbackPull)
    {
        const std::lock_guard mixLock(g_mixMutex);
        pullInputBlock(false);
        g_mixPos = MIX_FRAMES;
    }

    return 0;
}

std::int32_t iSNDdirectstop_()
{
    const std::lock_guard apiLock(g_apiMutex);

    g_active.store(false, std::memory_order_release);
    g_fallbackPull = false;

    SDL_AudioStream* stream = g_stream;
    g_stream = nullptr;
    if (stream != nullptr)
    {
        /* Waits for an in-flight callback to finish before freeing the
         * mixer state used by that callback. */
        SDL_SetAudioStreamGetCallback(stream, nullptr, nullptr);
        SDL_DestroyAudioStream(stream);
    }

    {
        const std::lock_guard mixLock(g_mixMutex);
        if (g_skippedMixerBlocks != 0)
        {
            std::fprintf(stderr, "audio: skipped %llu mixer blocks (sound lock busy)\n", static_cast<unsigned long long>(g_skippedMixerBlocks));
            g_skippedMixerBlocks = 0;
        }

        if (g_mixBuffer != nullptr)
        {
            nfsGuestFree(nfsGuestAddr(g_mixBuffer));
            g_mixBuffer = nullptr;
        }

        g_mixPos = MIX_FRAMES;
    }

    g_soundSection.store(nullptr, std::memory_order_release);
    return 0;
}

}

namespace nfs::game {

void shutdownAudio()
{
    iSNDdirectstop_();
}

}
