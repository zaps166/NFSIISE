#include "platform/gl_context.hpp"

#include <optional>
#include <string>

#include <SDL3/SDL.h>

namespace nfs::platform {

namespace {

struct GlAttributes
{
    int major;
    int minor;
    SDL_GLProfile profile;
};

GlAttributes attributesFor(GlApiKind kind)
{
    if (kind == GlApiKind::Es)
    {
        return {2, 0, SDL_GL_CONTEXT_PROFILE_ES};
    }

    return {2, 0, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY};
}

void setCommonAttributes()
{
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
}

}

GlContext::GlContext(SDL_Window* window, SDL_GLContextState* context, GlApiKind kind)
    : m_window(window), m_context(context), m_kind(kind)
{
}

GlContext::~GlContext()
{
    close();
}

GlContext::GlContext(GlContext&& other) noexcept
    : m_window(other.m_window), m_context(other.m_context), m_api(other.m_api), m_kind(other.m_kind)
{
    other.m_window = nullptr;
    other.m_context = nullptr;
}

GlContext& GlContext::operator=(GlContext&& other) noexcept
{
    if (this != &other)
    {
        close();
        m_window = other.m_window;
        m_context = other.m_context;
        m_api = other.m_api;
        m_kind = other.m_kind;
        other.m_window = nullptr;
        other.m_context = nullptr;
    }
    return *this;
}

std::optional<GlContext> GlContext::create(SDL_Window* window, GlApiKind kind, std::string& error)
{
    if (window == nullptr)
    {
        error = "cannot create an OpenGL context without a window";
        return std::nullopt;
    }

    const GlAttributes attributes = attributesFor(kind);
    setCommonAttributes();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, static_cast<int>(attributes.profile));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, attributes.major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, attributes.minor);

    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context == nullptr)
    {
        error = std::string("SDL_GL_CreateContext failed: ") + SDL_GetError();
        return std::nullopt;
    }

    GlContext result(window, context, kind);
    if (!result.m_api.load(error))
    {
        return std::nullopt;
    }

    return result;
}

std::optional<GlContext> GlContext::createPreferred(SDL_Window* window, std::string& error)
{
#ifdef __ANDROID__
    std::optional<GlContext> context = create(window, GlApiKind::Es, error);
    if (context)
    {
        return context;
    }
    error = "no usable OpenGL ES 2.0 context: " + error;
    return std::nullopt;
#else
    std::string desktopError;
    std::optional<GlContext> context = create(window, GlApiKind::Desktop, desktopError);
    if (context)
    {
        return context;
    }

    SDL_GL_ResetAttributes();

    std::string esError;
    context = create(window, GlApiKind::Es, esError);
    if (context)
    {
        return context;
    }

    error = "no usable OpenGL context, desktop: " + desktopError + ", ES: " + esError;
    return std::nullopt;
#endif
}

bool GlContext::makeCurrent(std::string& error)
{
    if (m_context == nullptr)
    {
        error = "OpenGL context is not created";
        return false;
    }

    if (!SDL_GL_MakeCurrent(m_window, m_context))
    {
        error = std::string("SDL_GL_MakeCurrent failed: ") + SDL_GetError();
        return false;
    }

    return true;
}

bool GlContext::adoptCurrent(std::string& error)
{
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    SDL_Window* window = SDL_GL_GetCurrentWindow();
    if (context == nullptr || window == nullptr)
    {
        /* The previous context is gone; avoid destroying its stale handle on shutdown. */
        m_window = nullptr;
        m_context = nullptr;
        error = "no current OpenGL context";
        return false;
    }

    GlApi api;
    if (!api.load(error))
    {
        /* Track the new context so close() releases it instead of the old handle. */
        m_window = window;
        m_context = context;
        return false;
    }

    m_window = window;
    m_context = context;
    m_api = api;
    return true;
}

bool GlContext::swap()
{
    if (m_window == nullptr)
    {
        return false;
    }

    return SDL_GL_SwapWindow(m_window);
}

bool GlContext::setVsync(bool enabled, std::string& error)
{
    if (!SDL_GL_SetSwapInterval(enabled ? 1 : 0))
    {
        error = std::string("SDL_GL_SetSwapInterval failed: ") + SDL_GetError();
        return false;
    }

    return true;
}

void GlContext::close()
{
    if (m_context != nullptr)
    {
        SDL_GL_DestroyContext(m_context);
        m_context = nullptr;
        m_window = nullptr;
    }
}

const GlApi& GlContext::api() const
{
    return m_api;
}

GlApiKind GlContext::kind() const
{
    return m_kind;
}

}
