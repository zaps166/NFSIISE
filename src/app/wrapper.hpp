#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>

struct SDL_Window;

namespace nfs::platform {
class GlContext;
class Window;
}

namespace nfs::app {

extern std::unique_ptr<platform::Window> g_window;
extern std::unique_ptr<platform::GlContext> g_glContext;
extern std::int32_t g_windowWidth;
extern std::int32_t g_windowHeight;
extern std::int32_t g_vsync;
extern std::int32_t g_displayMode;
extern bool g_startFullscreen;
extern bool g_windowResized;

/* Renderer selected by [video] renderer in nfs2se.toml. Empty means
 * "auto": desktop GL first, GLES2 as the fallback. */
extern std::string g_rendererRequest;

/* TOML: [input] track_window_focus (default false). The game pauses itself
 * on WM_KILLFOCUS, which is annoying during normal desktop use. */
extern bool g_trackWindowFocus;

/* Set by the SIGINT/SIGTERM handler; the message pump turns it into a quit. */
bool quitRequested();

/* Destroy the window (and its GL context) during the game's WM_DESTROY path. */
void closeWindow();

/* Win32 ExitProcess semantics: never returns. */
[[noreturn]] void exitProcess(std::int32_t exitCode);

/* Prints the message, shows an error dialog and terminates the process. */
[[noreturn]] void fatalError(const std::string& message);

/* True when called from the game/GL thread that owns event pumping. */
bool isGameThread();

bool setRendererRequest(std::string_view value);
void initialize();
void pumpMainThread();
SDL_Window* createWindow(void* windowProc);
bool ensureGlContext(std::string& error);
bool refreshGlContext(std::string& error);
/* Idempotent cleanup of wrapper-owned resources. */
void shutdown();

/* Perform pending SDL window/SDL_Quit teardown on the window thread.
 * Called from the game message loop while shutting down. */
void serviceVideoShutdown();

/* True once shutdown has begun; wrapper entry points must not touch SDL/GL. */
bool shuttingDown();

/* Protects SDL window/event/input access against shutdown and window destroy. */
std::shared_mutex& sdlMutex();

/* Shared-lock guard for wrapper entry points that touch SDL. Returns false
 * once shutdown has started instead of blocking on the exclusive lock. */
class SdlCallGuard
{
public:
    SdlCallGuard()
    {
        if (shuttingDown())
        {
            return;
        }
        m_lock.emplace(sdlMutex());
        m_allowed = !shuttingDown();
    }

    explicit operator bool() const
    {
        return m_allowed;
    }

private:
    std::optional<std::shared_lock<std::shared_mutex>> m_lock;
    bool m_allowed = false;
};

}
