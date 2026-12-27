#include "app/wrapper.hpp"

#include "abi/handle.hpp"
#include "app/config.hpp"
#include "game/audio.hpp"
#include "game/timer.hpp"
#include "glide/glide.hpp"
#include "platform/gl_context.hpp"
#include "platform/window.hpp"
#include "win32/dinput.hpp"
#include "win32/path.hpp"
#include "win32/user32.hpp"
#include "win32/winmm.hpp"
#include "win32/wsock32.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <SDL3/SDL.h>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <pthread.h>
#endif

using namespace std::chrono_literals;

namespace nfs::app {

constexpr const char* WINDOW_TITLE = "Need For Speed II SE";

[[noreturn]] void fatalError(const std::string& message)
{
    std::fprintf(stderr, "%s\n", message.c_str());
    {
        const SdlCallGuard guard;
        if (guard)
        {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, WINDOW_TITLE, message.c_str(), nullptr);
        }
    }
    std::fflush(nullptr);
    std::_Exit(-1);
}

std::unique_ptr<platform::Window> g_window;
std::unique_ptr<platform::GlContext> g_glContext;
/* Thread that created the SDL window and must destroy it. */
std::atomic<SDL_ThreadID> g_videoThread{0};
/* Thread that owns the GL context and its backend resources. */
std::atomic<SDL_ThreadID> g_glThread{0};
/* Thread that called SDL_Init() and should call SDL_Quit(). */
std::atomic<SDL_ThreadID> g_sdlThread{0};
constexpr int GAME_WIDTH = 640;
constexpr int GAME_HEIGHT = 480;

std::int32_t g_windowWidth = GAME_WIDTH;
std::int32_t g_windowHeight = GAME_HEIGHT;
std::int32_t g_vsync = 1;
std::atomic<std::int32_t> g_displayMode{DISPLAY_MODE_WIDESCREEN};
bool g_startFullscreen = true;
bool g_windowResized = false;
std::atomic<bool> g_fullAspectFrame{false};
std::atomic<bool> g_presentedFullAspect{false};
std::atomic<bool> g_pauseMenuOverlay{false};
std::string g_rendererRequest;
bool g_trackWindowFocus = false;
std::atomic<bool> g_shuttingDown{false};

namespace {

volatile std::sig_atomic_t g_quitSignal = 0;
volatile std::sig_atomic_t g_signalCount = 0;

std::mutex g_videoShutdownMutex;
std::condition_variable g_videoShutdownCondition;
bool g_videoShutdownRequested = false;
bool g_videoShutdownComplete = false;

void checkGameDirs()
{
    auto isDirectory = [](const char* path) {
        std::error_code error;
        return std::filesystem::is_directory(nfs::win32::resolvePath(path), error);
    };
    auto isRegularFile = [](const char* path) {
        std::error_code error;
        return std::filesystem::is_regular_file(nfs::win32::resolvePath(path), error);
    };

    if (!isDirectory("gamedata") || !isDirectory("fedata/pc"))
    {
        std::string message = "Can't find \"gamedata\" and/or \"fedata\" directories!";
#ifdef __ANDROID__
        message += "\nCopy the game data to: " + nfs::win32::pathToUtf8(nfs::win32::gameDirectory());
#endif
        fatalError(message);
    }

    constexpr const char* REQUIRED_FILES[] = {
        "text.eng",
        "text.fre",
        "text.ger",
        "text.ita",
        "text.spa",
        "text.swe",
    };
    for (const char* file : REQUIRED_FILES)
    {
        if (!isRegularFile(file))
        {
            fatalError("Missing " + std::string(file) + " file!");
        }
    }
}

void handleQuitSignal(int signalNumber)
{
    g_signalCount = static_cast<std::sig_atomic_t>(g_signalCount + 1);

    /* First SIGINT/SIGTERM asks the game to quit through its normal message
     * loop. A second one is an escape hatch: terminate immediately even if
     * game shutdown or a render thread is stuck. */
    if (g_signalCount > 1)
    {
        std::_Exit(128 + signalNumber);
    }

    g_quitSignal = 1;
}

}

bool isGameThread()
{
    const SDL_ThreadID glThread = g_glThread.load(std::memory_order_acquire);
    const SDL_ThreadID id = glThread != 0 ? glThread : g_sdlThread.load(std::memory_order_acquire);
    return id != 0 && SDL_GetCurrentThreadID() == id;
}

bool setRendererRequest(std::string_view value)
{
    if (value.empty() || value == "auto")
    {
        g_rendererRequest.clear();
        return true;
    }

    if (value == "opengl2" || value == "gles2")
    {
        g_rendererRequest = std::string(value);
        return true;
    }

    return false;
}

void initialize()
{
    static std::once_flag once;
    std::call_once(once, [] {
        std::printf("%s v%s\n", WINDOW_TITLE, NFS2SE_VERSION);
        std::fflush(stdout);

        SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#ifdef __ANDROID__
        SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft");
        SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
        SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "0");
        SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
#endif

        g_sdlThread.store(SDL_GetCurrentThreadID(), std::memory_order_release);
        if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_EVENTS))
        {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            std::exit(1);
        }

        nfs::win32::initializeUser32();

        std::signal(SIGINT, handleQuitSignal);
        std::signal(SIGTERM, handleQuitSignal);
#ifndef _WIN32
        /* A peer closing its TCP socket would otherwise kill the process on send(). */
        std::signal(SIGPIPE, SIG_IGN);
#endif

        checkGameDirs();

        /* The game draws its own cursor. */
        SDL_HideCursor();
    });
}

void pumpMainThread()
{
#ifdef __APPLE__
    if (pthread_main_np() != 0)
    {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.001, true);
    }
#endif
}

SDL_Window* createWindow(void* windowProc)
{
    const std::unique_lock lock(sdlMutex());
    if (shuttingDown())
    {
        return nullptr;
    }

    if (g_window)
    {
        nfs::win32::setWindowProc(windowProc);
        return g_window->handle();
    }

    platform::WindowConfig config;
    config.title = std::string(WINDOW_TITLE) + " v" + NFS2SE_VERSION;
    config.width = GAME_WIDTH;
    config.height = GAME_HEIGHT;
    config.minWidth = GAME_WIDTH;
    config.minHeight = GAME_HEIGHT;
    config.resizable = true;
    config.fullscreen = g_startFullscreen;

    std::string error;
    auto window = platform::Window::create(config, error);
    if (!window)
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        std::exit(1);
    }

    int pixelWidth = 0;
    int pixelHeight = 0;
    window->sizeInPixels(pixelWidth, pixelHeight);
    g_windowWidth = pixelWidth;
    g_windowHeight = pixelHeight;

    nfs::win32::setWindowProc(windowProc);
    g_window = std::make_unique<platform::Window>(std::move(*window));
    g_videoThread.store(SDL_GetCurrentThreadID(), std::memory_order_release);

    /* SDL3 does not enable text input by default; the game relies on WM_CHAR. */
    SDL_StartTextInput(g_window->handle());

    return g_window->handle();
}

bool ensureGlContext(std::string& error)
{
    if (g_glContext)
    {
        if (!g_glContext->makeCurrent(error))
        {
            return false;
        }

        return true;
    }

    if (!g_window)
    {
        error = "OpenGL context requested before the window was created";
        return false;
    }

    std::optional<platform::GlContext> context;
    if (g_rendererRequest == "opengl2")
    {
        context = platform::GlContext::create(g_window->handle(), platform::GlApiKind::Desktop, error);
    }
    else if (g_rendererRequest == "gles2")
    {
        context = platform::GlContext::create(g_window->handle(), platform::GlApiKind::Es, error);
    }
    else
    {
        context = platform::GlContext::createPreferred(g_window->handle(), error);
    }

    if (!context)
    {
        return false;
    }

    g_glContext = std::make_unique<platform::GlContext>(std::move(*context));

    if (!g_glContext->makeCurrent(error))
    {
        g_glContext.reset();
        return false;
    }
    g_glThread.store(SDL_GetCurrentThreadID(), std::memory_order_release);

    if (!g_glContext->setVsync(g_vsync != 0, error))
    {
        std::fprintf(stderr, "warning: %s\n", error.c_str());
    }

    return true;
}

bool refreshGlContext(std::string& error)
{
    if (!g_glContext)
    {
        return true;
    }
    return g_glContext->adoptCurrent(error);
}

bool shuttingDown()
{
    return g_shuttingDown.load(std::memory_order_acquire);
}

std::shared_mutex& sdlMutex()
{
    static std::shared_mutex mutex;
    return mutex;
}

void shutdown()
{
    static std::once_flag once;
    std::call_once(once, [] {
        g_shuttingDown.store(true, std::memory_order_release);
        nfs::game::shutdownTimer();
        nfs::game::shutdownAudio();
        nfs::win32::shutdownWinMM();
        nfs::win32::shutdownNetworking();

        const SDL_ThreadID currentThread = SDL_GetCurrentThreadID();
        bool ownsWindow = false;
        bool windowPresent = false;
        bool needVideoService = false;
        bool currentIsSdlMain = false;
        {
            const std::unique_lock sdlLock(sdlMutex());
            const SDL_ThreadID videoThread = g_videoThread.load(std::memory_order_acquire);
            const SDL_ThreadID sdlThread = g_sdlThread.load(std::memory_order_acquire);
            const SDL_ThreadID glThread = g_glThread.load(std::memory_order_acquire);
            ownsWindow = videoThread == 0 || videoThread == currentThread;
            windowPresent = g_window != nullptr;
            currentIsSdlMain = sdlThread == 0 || sdlThread == currentThread;
            needVideoService = !ownsWindow &&
                (windowPresent || (videoThread != 0 && videoThread == sdlThread));

            nfs::win32::shutdownUser32();
            nfs::win32::shutdownDirectInput();
            if (glThread == 0 || glThread == currentThread)
            {
                nfs::glide::device().shutdown();
                g_glContext.reset();
            }
            else
            {
                {
                    const std::lock_guard deviceLock(nfs::glide::deviceMutex());
                    nfs::glide::device().discardBackend();
                }
                if (ownsWindow)
                {
                    g_glContext.reset();
                }
            }
            if (ownsWindow)
            {
                g_window.reset();
            }
        }

        nfs::abi::HandleTable::releaseAll();

        bool videoTeardownComplete = true;
        if (needVideoService)
        {
            {
                const std::lock_guard lock(g_videoShutdownMutex);
                g_videoShutdownRequested = true;
                g_videoShutdownComplete = false;
            }
            g_videoShutdownCondition.notify_all();

            std::unique_lock lock(g_videoShutdownMutex);
            videoTeardownComplete = g_videoShutdownCondition.wait_for(lock, 2500ms, [] {
                return g_videoShutdownComplete;
            });
        }

        if (currentIsSdlMain && videoTeardownComplete)
        {
            SDL_Quit();
        }
    });
}

void serviceVideoShutdown()
{
    {
        const std::lock_guard lock(g_videoShutdownMutex);
        if (!g_videoShutdownRequested || g_videoShutdownComplete)
        {
            return;
        }
    }

    if (g_videoThread.load(std::memory_order_acquire) == 0 ||
        g_videoThread.load(std::memory_order_acquire) != SDL_GetCurrentThreadID())
    {
        return;
    }

    {
        const std::unique_lock sdlLock(sdlMutex());
        g_glContext.reset();
        g_window.reset();
    }

    if (g_sdlThread.load(std::memory_order_acquire) == 0 ||
        g_sdlThread.load(std::memory_order_acquire) == SDL_GetCurrentThreadID())
    {
        SDL_Quit();
    }

    {
        const std::lock_guard lock(g_videoShutdownMutex);
        g_videoShutdownComplete = true;
    }
    g_videoShutdownCondition.notify_all();
}

bool quitRequested()
{
    return g_quitSignal != 0;
}

void closeWindow()
{
    const std::unique_lock sdlLock(sdlMutex());
    if (shuttingDown())
    {
        return;
    }

    const std::lock_guard deviceLock(nfs::glide::deviceMutex());
    nfs::glide::device().discardBackend();
    g_glContext.reset();
    g_window.reset();
}

void exitProcess(std::int32_t exitCode)
{
    /* Guest threads are not joined; once shuttingDown() is set wrapper
     * entry points stop touching SDL/GL.  Clean up and terminate without
     * unwinding C++ destructors. */
    shutdown();
    std::fflush(nullptr);
    std::_Exit(exitCode);
}

}

extern "C" {

std::int32_t WrapperInit()
{
    nfs::app::initialize();
    return 0;
}

void* WrapperCreateWindow(void* windowProc)
{
    return nfs::app::createWindow(windowProc);
}

std::int32_t display_mode_set_wrap(std::int32_t mode)
{
    if (mode < nfs::app::DISPLAY_MODE_INTEGER_SCALING || mode > nfs::app::DISPLAY_MODE_WIDESCREEN)
    {
        mode = nfs::app::DISPLAY_MODE_WIDESCREEN;
    }

    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) != mode)
    {
        nfs::app::g_displayMode.store(mode, std::memory_order_relaxed);
        nfs::app::g_windowResized = true;
    }
    return 0;
}

}
