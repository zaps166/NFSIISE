#pragma once

#include <optional>
#include <string>

#include "platform/gl_api.hpp"

struct SDL_Window;
struct SDL_GLContextState;

namespace nfs::platform {

enum class GlApiKind
{
    Desktop,
    Es
};

class GlContext
{
public:
    GlContext() = default;
    ~GlContext();

    GlContext(const GlContext&) = delete;
    GlContext& operator=(const GlContext&) = delete;
    GlContext(GlContext&& other) noexcept;
    GlContext& operator=(GlContext&& other) noexcept;

    static std::optional<GlContext> create(SDL_Window* window, GlApiKind kind, std::string& error);

    /* Desktop GL 2.0 first, GLES2 as the fallback; GLES2 only on Android. */
    static std::optional<GlContext> createPreferred(SDL_Window* window, std::string& error);

    bool makeCurrent(std::string& error);
    bool adoptCurrent(std::string& error);
    bool swap();
    bool setVsync(bool enabled, std::string& error);
    void close();

    const GlApi& api() const;
    GlApiKind kind() const;

private:
    GlContext(SDL_Window* window, SDL_GLContextState* context, GlApiKind kind);

    SDL_Window* m_window = nullptr;
    SDL_GLContextState* m_context = nullptr;
    GlApi m_api;
    GlApiKind m_kind = GlApiKind::Desktop;
};

}
