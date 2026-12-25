#include "win32/user32.hpp"

#include "app/wrapper.hpp"
#include "glide/glide.hpp"
#include "platform/window.hpp"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <thread>

#include <SDL3/SDL.h>

using namespace std::chrono_literals;

extern "C" void wrap_stdcall4(void* game, void* function, void* argument0, std::int32_t argument1, std::int32_t argument2, std::int32_t argument3);

namespace nfs::win32 {

std::uint32_t g_lastKeyLParam = 1;
std::optional<nfs::abi::Msg> g_pendingMessage;

#ifdef __ANDROID__
std::mutex g_androidMessageMutex;
std::condition_variable g_androidMessageCondition;
std::deque<nfs::abi::Msg> g_androidMessages;
bool g_androidQuitRequested = false;
std::atomic<bool> g_androidForegroundPending{false};

void queueAndroidMessage(const nfs::abi::Msg& message)
{
    {
        const std::lock_guard lock(g_androidMessageMutex);
        g_androidMessages.push_back(message);
    }
    g_androidMessageCondition.notify_one();
}

void queueAndroidFocusMessage(std::uint32_t message)
{
    nfs::abi::Msg focus{};
    focus.message = message;
    queueAndroidMessage(focus);
}

void queueAndroidQuit()
{
    {
        const std::lock_guard lock(g_androidMessageMutex);
        g_androidQuitRequested = true;
    }
    g_androidMessageCondition.notify_all();
}
#endif

namespace {

struct TouchState
{
    std::mutex mutex;
    bool active = false;
    SDL_TouchID identifier = 0;
    SDL_FingerID fingerIdentifier = 0;
    float deltaX = 0.0F;
    float deltaY = 0.0F;
    std::chrono::steady_clock::time_point timeStamp{};
    float dxy = 0.0F;
    bool tapCandidate = false;
};

TouchState g_touch;

void clearTouchLocked()
{
    g_touch.active = false;
    g_touch.identifier = 0;
    g_touch.fingerIdentifier = 0;
    g_touch.deltaX = 0.0F;
    g_touch.deltaY = 0.0F;
    g_touch.timeStamp = {};
    g_touch.dxy = 0.0F;
    g_touch.tapCandidate = false;
}

void* g_windowProc = nullptr;
std::mutex g_tapTimerMutex;
std::atomic<SDL_TimerID> g_tapEnterTimerId{0};
std::atomic<SDL_WindowID> g_focusedWindowId{0};

void cancelTapEnterTimer()
{
    const SDL_TimerID timerId = g_tapEnterTimerId.exchange(0, std::memory_order_acq_rel);
    if (timerId != 0)
    {
        SDL_RemoveTimer(timerId);
    }
}

Uint32 tapEnterTimerCallback(void* userdata, SDL_TimerID, Uint32 interval)
{
    const auto windowId = static_cast<SDL_WindowID>(reinterpret_cast<std::uintptr_t>(userdata));
    const std::lock_guard lock(g_tapTimerMutex);
    if (nfs::app::shuttingDown())
    {
        g_tapEnterTimerId.store(0, std::memory_order_relaxed);
        return 0;
    }

    SDL_Event event{};
    event.key.key = SDLK_RETURN;
    event.key.scancode = SDL_SCANCODE_RETURN;
    event.key.windowID = windowId;

    if (interval == 1)
    {
        if (windowId == 0 || g_focusedWindowId.load(std::memory_order_relaxed) != windowId)
        {
            g_tapEnterTimerId.store(0, std::memory_order_relaxed);
            return 0;
        }

        event.type = SDL_EVENT_KEY_DOWN;
        event.key.down = true;
        if (!SDL_PushEvent(&event))
        {
            g_tapEnterTimerId.store(0, std::memory_order_relaxed);
            return 0;
        }
        return 100;
    }

    event.type = SDL_EVENT_KEY_UP;
    SDL_PushEvent(&event);
    g_tapEnterTimerId.store(0, std::memory_order_relaxed);
    return 0;
}

constexpr std::uint8_t SDL_TO_WIN32_SCANCODE[100] = {
    0x00, 0x00, 0x00, 0x00, 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21,
    0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32, 0x31, 0x18, 0x19,
    0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C,
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    0x1C, 0x01, 0x0E, 0x0F, 0x39, 0x0C, 0x0D, 0x1A, 0x1B, 0x2B,
    0x00, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3A, 0x3B, 0x3C,
    0x3D, 0x3E, 0x3F, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,
    0x37, 0x46, 0x59, 0x52, 0x47, 0x49, 0x53, 0x4F, 0x51, 0x4D,
    0x4B, 0x50, 0x48, 0x45, 0x35, 0x37, 0x4A, 0x4E, 0x1C, 0x4F,
    0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52, 0x53
};

std::uint32_t translateKey(SDL_Keycode symbol)
{
    switch (symbol)
    {
    case SDLK_BACKSPACE:
        return 0x08;
    case SDLK_TAB:
        return 0x09;
    case SDLK_RETURN:
        return 0x0D;
    case SDLK_ESCAPE:
        return 0x1B;
    case SDLK_LSHIFT:
    case SDLK_RSHIFT:
        return 0x10;
    case SDLK_PAGEDOWN:
        return 0x21;
    case SDLK_PAGEUP:
        return 0x22;
    case SDLK_END:
        return 0x23;
    case SDLK_HOME:
        return 0x24;
    case SDLK_LEFT:
        return 0x25;
    case SDLK_UP:
        return 0x26;
    case SDLK_RIGHT:
        return 0x27;
    case SDLK_DOWN:
        return 0x28;
    case SDLK_INSERT:
        return 0x2D;
    case SDLK_DELETE:
        return 0x2E;
    case SDLK_KP_0:
        return 0x60;
    case SDLK_KP_1:
        return 0x61;
    case SDLK_KP_2:
        return 0x62;
    case SDLK_KP_3:
        return 0x63;
    case SDLK_KP_4:
        return 0x64;
    case SDLK_KP_5:
        return 0x65;
    case SDLK_KP_6:
        return 0x66;
    case SDLK_KP_7:
        return 0x67;
    case SDLK_KP_8:
        return 0x68;
    case SDLK_KP_9:
        return 0x69;
    case SDLK_KP_MULTIPLY:
        return 0x6A;
    case SDLK_KP_PLUS:
        return 0x6B;
    case SDLK_KP_MINUS:
        return 0x6D;
    case SDLK_KP_PERIOD:
        return 0x6E;
    case SDLK_KP_DIVIDE:
        return 0x6F;
    case SDLK_EQUALS:
        return 0xBB;
    case SDLK_MINUS:
        return 0xBD;
    case SDLK_PERIOD:
        return 0xBE;
    case SDLK_GRAVE:
        return 0xC0;
    case SDLK_APOSTROPHE:
        return 0xDE;
    case SDLK_KP_ENTER:
        return 0x0D;
    default:
        break;
    }

    if (symbol >= SDLK_A && symbol <= SDLK_Z)
    {
        return static_cast<std::uint32_t>(symbol) & ~0x20u;
    }
    if (symbol < 0x40000000u)
    {
        return static_cast<std::uint32_t>(symbol);
    }
    return 0;
}

bool isCharacterKey(SDL_Keycode symbol)
{
    /* The game relies on WM_CHAR for these keys as well as WM_KEYDOWN. */
    return symbol >= SDLK_BACKSPACE && symbol < SDLK_SPACE;
}

}

namespace touch_detail {

bool processTouchEvent(const SDL_Event& event, bool directDevice)
{
    const std::lock_guard lock(g_touch.mutex);
    switch (event.type)
    {
    case SDL_EVENT_FINGER_DOWN: {
        const SDL_TouchFingerEvent& finger = event.tfinger;
        if (!g_touch.active && directDevice)
        {
            g_touch.active = true;
            g_touch.identifier = finger.touchID;
            g_touch.fingerIdentifier = finger.fingerID;
            g_touch.timeStamp = std::chrono::steady_clock::now();
            g_touch.deltaX = 0.0F;
            g_touch.deltaY = 0.0F;
            g_touch.dxy = 0.0F;
            g_touch.tapCandidate = true;
        }
        return true;
    }
    case SDL_EVENT_FINGER_UP: {
        const SDL_TouchFingerEvent& finger = event.tfinger;
        if (g_touch.active && g_touch.identifier == finger.touchID &&
            g_touch.fingerIdentifier == finger.fingerID)
        {
            if (g_touch.tapCandidate &&
                std::chrono::steady_clock::now() - g_touch.timeStamp < 250ms)
            {
                const std::lock_guard timerLock(g_tapTimerMutex);
                if (g_tapEnterTimerId.load(std::memory_order_relaxed) == 0)
                {
                    void* userdata = reinterpret_cast<void*>(static_cast<std::uintptr_t>(finger.windowID));
                    const SDL_TimerID timerId = SDL_AddTimer(1, tapEnterTimerCallback, userdata);
                    if (timerId == 0)
                    {
                        std::fprintf(stderr, "warning: SDL_AddTimer failed: %s\n", SDL_GetError());
                    }
                    g_tapEnterTimerId.store(timerId, std::memory_order_relaxed);
                }
            }
            clearTouchLocked();
        }
        return true;
    }
    case SDL_EVENT_FINGER_CANCELED: {
        const SDL_TouchFingerEvent& finger = event.tfinger;
        if (g_touch.active && g_touch.identifier == finger.touchID &&
            g_touch.fingerIdentifier == finger.fingerID)
        {
            clearTouchLocked();
        }
        return true;
    }
    case SDL_EVENT_FINGER_MOTION: {
        const SDL_TouchFingerEvent& finger = event.tfinger;
        if (g_touch.active && g_touch.identifier == finger.touchID &&
            g_touch.fingerIdentifier == finger.fingerID)
        {
            g_touch.deltaX += finger.dx;
            g_touch.deltaY += finger.dy;
            if (g_touch.tapCandidate)
            {
                g_touch.dxy += std::fabs(finger.dx) + std::fabs(finger.dy);
                if (g_touch.dxy >= 0.01F)
                {
                    /* Don't synthesize a tap after movement exceeded the tap threshold. */
                    g_touch.tapCandidate = false;
                }
            }
        }
        return true;
    }
    default:
        return false;
    }
}

}

bool processTouchEvent(const SDL_Event& event)
{
    const bool directDevice =
        event.type == SDL_EVENT_FINGER_DOWN &&
        SDL_GetTouchDeviceType(event.tfinger.touchID) == SDL_TOUCH_DEVICE_DIRECT;
    return touch_detail::processTouchEvent(event, directDevice);
}

void resetTouchState()
{
    const std::lock_guard lock(g_touch.mutex);
    clearTouchLocked();
}

TouchDelta consumeTouchDelta()
{
    const std::lock_guard lock(g_touch.mutex);
    TouchDelta result{};
    result.active = g_touch.active;
    if (g_touch.active)
    {
        result.deltaX = g_touch.deltaX;
        result.deltaY = g_touch.deltaY;
    }
    g_touch.deltaX = 0.0F;
    g_touch.deltaY = 0.0F;
    return result;
}

void discardTouchDelta()
{
    const std::lock_guard lock(g_touch.mutex);
    g_touch.deltaX = 0.0F;
    g_touch.deltaY = 0.0F;
}

void updateWindowMetrics()
{
    if (!nfs::app::g_window)
    {
        return;
    }

    int width = 0;
    int height = 0;
    nfs::app::g_window->sizeInPixels(width, height);
    nfs::app::g_windowWidth = width;
    nfs::app::g_windowHeight = height;
    nfs::app::g_windowResized = true;
}

bool keyEvent(const SDL_Event& event, nfs::abi::Msg* message)
{
    const bool pressed = event.type == SDL_EVENT_KEY_DOWN;
    const SDL_Keycode symbol = event.key.key;
    const SDL_Scancode scancode = event.key.scancode;
    message->message = pressed ? nfs::abi::WM_KEYDOWN : nfs::abi::WM_KEYUP;
    message->wParam = translateKey(symbol);
    message->lParam = 1;

    if (static_cast<std::uint32_t>(scancode) < 100)
    {
        message->lParam |= static_cast<std::uint32_t>(SDL_TO_WIN32_SCANCODE[static_cast<std::size_t>(scancode)]) << 16;
    }

    g_lastKeyLParam = message->lParam;
    return true;
}

void setWindowProc(void* procedure)
{
    g_windowProc = procedure;
}

void* windowProc()
{
    return g_windowProc;
}

namespace {

#ifdef __ANDROID__
bool SDLCALL appEventWatch(void*, SDL_Event* event)
{
    switch (event->type)
    {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        cancelTapEnterTimer();
        nfs::win32::resetTouchState();
        nfs::glide::device().suspendContext();
        nfs::win32::queueAndroidFocusMessage(nfs::abi::WM_KILLFOCUS);
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        nfs::win32::g_androidForegroundPending.store(true, std::memory_order_release);
        nfs::win32::queueAndroidFocusMessage(nfs::abi::WM_SETFOCUS);
        break;
    default:
        break;
    }
    return true;
}

void processAndroidEvent(const SDL_Event& event)
{
    nfs::abi::Msg message{};
    switch (event.type)
    {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        nfs::win32::g_focusedWindowId.store(0, std::memory_order_relaxed);
        nfs::win32::resetTouchState();
        nfs::win32::queueAndroidQuit();
        break;
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        nfs::win32::updateWindowMetrics();
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        nfs::win32::g_focusedWindowId.store(event.window.windowID, std::memory_order_relaxed);
        if (nfs::app::g_trackWindowFocus)
        {
            message.message = nfs::abi::WM_SETFOCUS;
            nfs::win32::queueAndroidMessage(message);
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (nfs::win32::g_focusedWindowId.load(std::memory_order_relaxed) == event.window.windowID)
        {
            nfs::win32::g_focusedWindowId.store(0, std::memory_order_relaxed);
        }
        nfs::win32::resetTouchState();
        if (nfs::app::g_trackWindowFocus)
        {
            message.message = nfs::abi::WM_KILLFOCUS;
            nfs::win32::queueAndroidMessage(message);
        }
        break;
    case SDL_EVENT_RENDER_DEVICE_RESET: {
        std::string error;
        if (!nfs::app::refreshGlContext(error))
        {
            std::fprintf(stderr, "warning: refresh OpenGL context failed: %s\n", error.c_str());
            break;
        }
        nfs::glide::device().recreateBackend();
        nfs::app::g_windowResized = true;
        break;
    }
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        SDL_Event key = event;
        if (key.key.key == SDLK_AC_BACK)
        {
            key.key.key = SDLK_ESCAPE;
            key.key.scancode = SDL_SCANCODE_ESCAPE;
        }
        if (key.type == SDL_EVENT_KEY_DOWN && key.key.key == SDLK_RETURN && (key.key.mod & SDL_KMOD_ALT))
        {
            /* Consume every Alt+Enter key-down, including auto-repeat; only
             * the initial press toggles fullscreen. */
            if (!key.key.repeat && nfs::app::g_window)
            {
                nfs::app::g_window->toggleFullscreen();
            }
            break;
        }
        nfs::win32::keyEvent(key, &message);
        nfs::win32::queueAndroidMessage(message);
        if (key.type == SDL_EVENT_KEY_DOWN && nfs::win32::isCharacterKey(key.key.key))
        {
            message.message = nfs::abi::WM_CHAR;
            nfs::win32::queueAndroidMessage(message);
        }
        break;
    }
    case SDL_EVENT_TEXT_INPUT:
        message.message = nfs::abi::WM_CHAR;
        message.wParam = static_cast<std::uint32_t>(static_cast<unsigned char>(event.text.text[0]));
        message.lParam = nfs::win32::g_lastKeyLParam;
        nfs::win32::queueAndroidMessage(message);
        break;
    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
    case SDL_EVENT_FINGER_MOTION:
        nfs::win32::processTouchEvent(event);
        break;
    case SDL_EVENT_USER:
        message.message = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(event.user.data1));
        message.wParam = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(event.user.data2));
        message.lParam = static_cast<std::uint32_t>(event.user.code);
        nfs::win32::queueAndroidMessage(message);
        break;
    default:
        break;
    }
}
#endif

}

void pumpEvents(bool throttle)
{
    (void)throttle;
#ifdef __ANDROID__
    if (!nfs::app::isGameThread())
    {
        return;
    }

    if (throttle)
    {
        static std::optional<std::chrono::steady_clock::time_point> lastPoll;
        const auto now = std::chrono::steady_clock::now();
        if (lastPoll && now - *lastPoll < 10ms)
        {
            return;
        }
        lastPoll = now;
    }

    const nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return;
    }

    SDL_Event event{};
    while (SDL_PollEvent(&event))
    {
        processAndroidEvent(event);
    }

    if (g_androidForegroundPending.load(std::memory_order_acquire))
    {
        std::string error;
        if (nfs::app::refreshGlContext(error))
        {
            g_androidForegroundPending.store(false, std::memory_order_release);
            nfs::glide::device().resumeContext();
        }
        else
        {
            std::fprintf(stderr, "warning: refresh OpenGL context failed: %s\n", error.c_str());
        }
    }
#endif
}

void initializeUser32()
{
#ifdef __ANDROID__
    if (!SDL_AddEventWatch(appEventWatch, nullptr))
    {
        std::fprintf(stderr, "warning: SDL_AddEventWatch failed: %s\n", SDL_GetError());
    }
#endif
}

void shutdownUser32()
{
#ifdef __ANDROID__
    SDL_RemoveEventWatch(appEventWatch, nullptr);
    {
        const std::lock_guard lock(g_androidMessageMutex);
        g_androidMessages.clear();
        g_androidQuitRequested = false;
    }
    g_androidMessageCondition.notify_all();
    g_androidForegroundPending.store(false, std::memory_order_relaxed);
#endif

    cancelTapEnterTimer();

    resetTouchState();
    const std::lock_guard lock(g_tapTimerMutex);
    g_focusedWindowId.store(0, std::memory_order_relaxed);
}

}

extern "C" {

std::int32_t DefWindowProcA_wrap(void* hWnd, std::int32_t message, std::int32_t wParam, std::int32_t lParam)
{
    (void)hWnd;
    (void)wParam;
    (void)lParam;

    if (message == static_cast<std::int32_t>(nfs::abi::WM_DESTROY))
    {
        nfs::app::closeWindow();
    }
    return 0;
}

std::int32_t DestroyWindow_wrap(void* hWnd)
{
    (void)hWnd;

    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }

#ifdef __ANDROID__
    nfs::abi::Msg message{};
    message.message = nfs::abi::WM_DESTROY;
    nfs::win32::queueAndroidMessage(message);
    return 1;
#else
    SDL_Event event{};
    event.type = SDL_EVENT_USER;
    event.user.data1 = reinterpret_cast<void*>(static_cast<std::intptr_t>(nfs::abi::WM_DESTROY));
    return SDL_PushEvent(&event) ? 1 : 0;
#endif
}

std::int32_t DispatchMessageA_wrap(void* game, void* messagePointer)
{
    auto* message = static_cast<nfs::abi::Msg*>(messagePointer);
    if (message == nullptr || nfs::app::shuttingDown())
    {
        return 0;
    }

    void* procedure = nullptr;
    SDL_Window* windowHandle = nullptr;
    {
        const std::shared_lock lock(nfs::app::sdlMutex());
        if (nfs::app::shuttingDown())
        {
            return 0;
        }
        procedure = nfs::win32::windowProc();
        if (!nfs::app::g_window)
        {
            return 0;
        }
        windowHandle = nfs::app::g_window->handle();
    }

    if (procedure == nullptr || windowHandle == nullptr)
    {
        return 0;
    }

    wrap_stdcall4(game, procedure, windowHandle, static_cast<std::int32_t>(message->message), static_cast<std::int32_t>(message->wParam), static_cast<std::int32_t>(message->lParam));
    return 0;
}

std::int32_t GetKeyboardType_wrap(std::int32_t typeFlag)
{
    (void)typeFlag;
    return 0;
}

std::int32_t GetMessageA_wrap(void* messagePointer, void* hWnd, std::int32_t filterMin, std::int32_t filterMax)
{
    (void)hWnd;
    (void)filterMin;
    (void)filterMax;

    auto* message = static_cast<nfs::abi::Msg*>(messagePointer);
    if (message == nullptr)
    {
        return -1;
    }

#ifdef __ANDROID__
    for (;;)
    {
        if (nfs::app::shuttingDown())
        {
            nfs::app::serviceVideoShutdown();
            nfs::app::pumpMainThread();
            std::this_thread::sleep_for(10ms);
            continue;
        }

        if (nfs::app::quitRequested())
        {
            /* exitProcess() cleans up wrapper resources before terminating. */
            nfs::app::exitProcess(0);
        }

        std::unique_lock lock(nfs::win32::g_androidMessageMutex);
        if (nfs::win32::g_androidMessages.empty() && !nfs::win32::g_androidQuitRequested)
        {
            nfs::win32::g_androidMessageCondition.wait_for(lock, 10ms, [] {
                return !nfs::win32::g_androidMessages.empty() || nfs::win32::g_androidQuitRequested;
            });
        }
        if (!nfs::win32::g_androidMessages.empty())
        {
            *message = nfs::win32::g_androidMessages.front();
            nfs::win32::g_androidMessages.pop_front();
            return 1;
        }
        if (nfs::win32::g_androidQuitRequested)
        {
            nfs::win32::g_androidQuitRequested = false;
            return 0;
        }
    }
#else
    for (;;)
    {
        if (nfs::app::shuttingDown())
        {
            /* Returning 0 here makes the game treat it as WM_QUIT and re-enter
             * its cleanup loop from the detached message thread; park until
             * exitProcess() terminates the process instead. */
            nfs::app::serviceVideoShutdown();
            nfs::app::pumpMainThread();
            std::this_thread::sleep_for(10ms);
            continue;
        }

        std::shared_lock lock(nfs::app::sdlMutex());
        if (nfs::app::shuttingDown())
        {
            lock.unlock();
            nfs::app::serviceVideoShutdown();
            nfs::app::pumpMainThread();
            std::this_thread::sleep_for(10ms);
            continue;
        }

        if (nfs::win32::g_pendingMessage)
        {
            *message = *nfs::win32::g_pendingMessage;
            nfs::win32::g_pendingMessage.reset();
            return 1;
        }

        if (nfs::app::quitRequested())
        {
            /* exitProcess() cleans up wrapper resources before terminating. */
            lock.unlock();
            nfs::app::exitProcess(0);
        }

        SDL_Event event{};
        if (!SDL_WaitEventTimeout(&event, 1))
        {
            continue;
        }

        std::memset(message, 0, sizeof(*message));

        switch (event.type)
        {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            nfs::win32::g_focusedWindowId.store(0, std::memory_order_relaxed);
            nfs::win32::resetTouchState();
            return 0;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            nfs::win32::updateWindowMetrics();
            continue;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            nfs::win32::g_focusedWindowId.store(event.window.windowID, std::memory_order_relaxed);
            if (!nfs::app::g_trackWindowFocus)
            {
                continue;
            }
            message->message = nfs::abi::WM_SETFOCUS;
            return 1;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (nfs::win32::g_focusedWindowId.load(std::memory_order_relaxed) == event.window.windowID)
            {
                nfs::win32::g_focusedWindowId.store(0, std::memory_order_relaxed);
            }
            nfs::win32::resetTouchState();
            if (!nfs::app::g_trackWindowFocus)
            {
                continue;
            }
            message->message = nfs::abi::WM_KILLFOCUS;
            return 1;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT))
            {
                /* Consume every Alt+Enter key-down, including auto-repeat; only
                 * the initial press toggles fullscreen. */
                if (!event.key.repeat && nfs::app::g_window)
                {
                    nfs::app::g_window->toggleFullscreen();
                }
                continue;
            }
            nfs::win32::keyEvent(event, message);
            if (event.type == SDL_EVENT_KEY_DOWN && nfs::win32::isCharacterKey(event.key.key))
            {
                nfs::abi::Msg character = *message;
                character.message = nfs::abi::WM_CHAR;
                nfs::win32::g_pendingMessage = character;
            }
            return 1;
        case SDL_EVENT_TEXT_INPUT:
            message->message = nfs::abi::WM_CHAR;
            message->wParam = static_cast<std::uint32_t>(static_cast<unsigned char>(event.text.text[0]));
            message->lParam = nfs::win32::g_lastKeyLParam;
            return 1;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
        case SDL_EVENT_FINGER_MOTION:
            nfs::win32::processTouchEvent(event);
            continue;
        case SDL_EVENT_USER:
            message->message = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(event.user.data1));
            message->wParam = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(event.user.data2));
            message->lParam = static_cast<std::uint32_t>(event.user.code);
            return 1;
        default:
            continue;
        }
    }
#endif
}

std::int32_t MessageBoxA_wrap(void* hWnd, void* text, void* caption, std::int32_t type)
{
    (void)hWnd;
    (void)type;

    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 1;
    }

    const char* messageText = text != nullptr ? static_cast<const char*>(text) : "";
    const char* messageCaption = caption != nullptr ? static_cast<const char*>(caption) : "NFS II SE";
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, messageCaption, messageText, nfs::app::g_window ? nfs::app::g_window->handle() : nullptr);
    return 1;
}

std::int32_t PostMessageA_wrap(void* hWnd, std::int32_t message, std::int32_t wParam, std::int32_t lParam)
{
    (void)hWnd;

    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }

    if (message >= static_cast<std::int32_t>(nfs::abi::WM_USER))
    {
#ifdef __ANDROID__
        nfs::abi::Msg queued{};
        queued.message = static_cast<std::uint32_t>(message);
        queued.wParam = static_cast<std::uint32_t>(wParam);
        queued.lParam = static_cast<std::uint32_t>(lParam);
        nfs::win32::queueAndroidMessage(queued);
        return 1;
#else
        SDL_Event event{};
        event.type = SDL_EVENT_USER;
        event.user.data1 = reinterpret_cast<void*>(static_cast<std::intptr_t>(message));
        event.user.data2 = reinterpret_cast<void*>(static_cast<std::intptr_t>(wParam));
        event.user.code = lParam;
        return SDL_PushEvent(&event) ? 1 : 0;
#endif
    }

    return 0;
}

}
