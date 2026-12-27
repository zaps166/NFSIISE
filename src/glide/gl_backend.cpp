#include "glide/gl_backend.hpp"

#include "app/config.hpp"
#include "app/wrapper.hpp"
#include "platform/window.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL_video.h>

namespace nfs::glide {

namespace {

const char* vertexPreamble(platform::GlApiKind kind)
{
    return kind == platform::GlApiKind::Es ? "precision mediump float;\n" : "#version 110\n";
}

const char* fragmentPreamble(platform::GlApiKind kind)
{
    return kind == platform::GlApiKind::Es ? "precision mediump float;\n" : "#version 110\n";
}

const char* GAME_VERTEX_BODY = R"(
attribute vec3 aPosition;
attribute vec4 aColor;
attribute vec3 aTexCoord;
attribute float aFog;

varying vec4 vColor;
varying vec3 vTexCoord;
varying float vFog;

uniform mat4 uMatrix;

void main()
{
    vColor = aColor;
    vTexCoord = aTexCoord;
    vFog = aFog;
    gl_Position = uMatrix * vec4(aPosition, 1.0);
}
)";

const char* GAME_FRAGMENT_BODY = R"(
varying vec4 vColor;
varying vec3 vTexCoord;
varying float vFog;

uniform sampler2D uTextureSampler;
uniform float uTextureEnabled;
uniform float uFogEnabled;
uniform vec3 uFogColor;

void main()
{
    vec4 texel = uTextureEnabled * texture2D(uTextureSampler, vTexCoord.st / vTexCoord.z);
    vec4 result = vColor * ((1.0 - uTextureEnabled) + texel);

    if (result.a <= 16.0 / 255.0)
    {
        discard;
    }

    result.rgb = mix(uFogColor, result.rgb, 1.0 - (1.0 - vFog) * uFogEnabled);

    gl_FragColor = result;
}
)";

const char* DISPLAY_VERTEX_BODY = R"(
attribute vec2 aPosition;
attribute vec2 aTexCoord;

varying vec2 vTexCoord;

void main()
{
    vTexCoord = aTexCoord;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

const char* DISPLAY_FRAGMENT_BODY = R"(
varying vec2 vTexCoord;

uniform sampler2D uTextureSampler;
uniform float uGamma;

void main()
{
    vec4 texel = texture2D(uTextureSampler, vTexCoord);
    texel.rgb = pow(texel.rgb, vec3(1.0 / uGamma));
    gl_FragColor = texel;
}
)";

const char* OVERLAY_VERTEX_BODY = R"(
attribute vec2 aPosition;
attribute vec2 aTexCoord;
attribute vec4 aColor;

varying vec2 vTexCoord;
varying vec2 vScreenCoord;
varying vec4 vColor;

void main()
{
    vTexCoord = aTexCoord;
    vScreenCoord = vec2(aPosition.x / 640.0, 1.0 - aPosition.y / 480.0);
    vColor = aColor;
    /* Positions use the native 640x480 game coordinate system. */
    gl_Position = vec4(aPosition.x / 320.0 - 1.0, 1.0 - aPosition.y / 240.0, 0.0, 1.0);
}
)";

const char* OVERLAY_FRAGMENT_BODY = R"(
varying vec2 vTexCoord;
varying vec2 vScreenCoord;
varying vec4 vColor;

uniform sampler2D uTextureSampler;
uniform sampler2D uMirrorSampler;
uniform sampler2D uMirrorMaskSampler;
uniform float uTextureEnabled;
uniform float uMirrorMode;

void main()
{
    vec4 texel = texture2D(uTextureSampler, vTexCoord);
    if (uMirrorMode > 0.5)
    {
        if (texture2D(uMirrorMaskSampler, vTexCoord).r > 0.5)
        {
            gl_FragColor = vec4(texture2D(uMirrorSampler, vScreenCoord).rgb, 1.0);
            return;
        }
        if (texel.a <= 0.0)
        {
            discard;
        }
        gl_FragColor = vColor * texel;
        return;
    }

    vec4 result = vColor * mix(vec4(1.0), texel, uTextureEnabled);
    if (result.a <= 0.0)
    {
        discard;
    }
    gl_FragColor = result;
}
)";

constexpr float DISPLAY_TEXTURE_COORDS[4][2] = {
    {0.0F, 1.0F},
    {0.0F, 0.0F},
    {1.0F, 1.0F},
    {1.0F, 0.0F},
};

constexpr float DISPLAY_VERTICES[4][2] = {
    {-1.0F, +1.0F},
    {-1.0F, -1.0F},
    {+1.0F, +1.0F},
    {+1.0F, -1.0F},
};

std::string shaderLog(const platform::GlApi& api, GLuint shader)
{
    GLint length = 0;
    api.getShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1)
    {
        return {};
    }

    std::vector<char> log(static_cast<std::size_t>(length));
    GLsizei written = 0;
    api.getShaderInfoLog(shader, length, &written, log.data());
    return std::string(log.data(), static_cast<std::size_t>(written));
}

std::string programLog(const platform::GlApi& api, GLuint program)
{
    GLint length = 0;
    api.getProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1)
    {
        return {};
    }

    std::vector<char> log(static_cast<std::size_t>(length));
    GLsizei written = 0;
    api.getProgramInfoLog(program, length, &written, log.data());
    return std::string(log.data(), static_cast<std::size_t>(written));
}

}

GlBackend::GlBackend(const platform::GlApi& api, platform::GlApiKind kind)
    : m_api(&api), m_kind(kind)
{
}

bool GlBackend::initialize(std::string& error)
{
    if (m_initialized)
    {
        return true;
    }

    m_activeTextureUnit = TEXTURE_UNIT;
    m_boundTexture[0] = 0;
    m_boundTexture[1] = 0;
    m_boundTexture[2] = 0;
    const auto* version = reinterpret_cast<const char*>(m_api->getString(GL_VERSION));
    const auto* renderer = reinterpret_cast<const char*>(m_api->getString(GL_RENDERER));
    std::printf(
        "video: %s (%s / %s)\n",
        m_kind == platform::GlApiKind::Es ? "OpenGL ES 2.0" : "OpenGL 2.0",
        renderer != nullptr ? renderer : "?",
        version != nullptr ? version : "?");

    if (!createPrograms(error))
    {
        std::fprintf(stderr, "video: shader setup failed (GL error 0x%04X)\n", static_cast<unsigned>(m_api->getError()));
        return false;
    }

    m_api->enable(GL_SCISSOR_TEST);
    m_api->disable(GL_DITHER);
    m_api->depthFunc(GL_LEQUAL);
    m_api->pixelStorei(GL_UNPACK_ALIGNMENT, 1);

    const std::uint8_t whitePixel[4] = {255, 255, 255, 255};
    m_api->genTextures(1, &m_overlayWhiteTexture);
    bindTextureId(m_overlayWhiteTexture);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePixel);
    bindTextureId(0);

    m_textureIds.assign(TEXTURE_MEMORY_SIZE / 4, 0);
    m_gameVertexSource = nullptr;
    m_initialized = true;
    bindGameProgram();
    return true;
}

void GlBackend::shutdown()
{
    if (m_api == nullptr)
    {
        return;
    }

    destroyTextures();
    destroyTarget();

    if (m_gameProgram != 0)
    {
        m_api->deleteProgram(m_gameProgram);
        m_gameProgram = 0;
    }
    if (m_gameVertexShader != 0)
    {
        m_api->deleteShader(m_gameVertexShader);
        m_gameVertexShader = 0;
    }
    if (m_gameFragmentShader != 0)
    {
        m_api->deleteShader(m_gameFragmentShader);
        m_gameFragmentShader = 0;
    }

    if (m_displayProgram != 0)
    {
        m_api->deleteProgram(m_displayProgram);
        m_displayProgram = 0;
    }
    if (m_displayVertexShader != 0)
    {
        m_api->deleteShader(m_displayVertexShader);
        m_displayVertexShader = 0;
    }
    if (m_displayFragmentShader != 0)
    {
        m_api->deleteShader(m_displayFragmentShader);
        m_displayFragmentShader = 0;
    }

    if (m_overlayProgram != 0)
    {
        m_api->deleteProgram(m_overlayProgram);
        m_overlayProgram = 0;
    }
    if (m_overlayVertexShader != 0)
    {
        m_api->deleteShader(m_overlayVertexShader);
        m_overlayVertexShader = 0;
    }
    if (m_overlayFragmentShader != 0)
    {
        m_api->deleteShader(m_overlayFragmentShader);
        m_overlayFragmentShader = 0;
    }

    for (GLuint& id : m_overlayTextureIds)
    {
        if (id != 0)
        {
            m_api->deleteTextures(1, &id);
        }
    }
    m_overlayTextureIds.clear();
    if (m_overlayWhiteTexture != 0)
    {
        m_api->deleteTextures(1, &m_overlayWhiteTexture);
        m_overlayWhiteTexture = 0;
    }

    m_currentProgram = 0;
    m_gameVertexSource = nullptr;
    m_textureIds.clear();
    m_boundTexture[0] = 0;
    m_boundTexture[1] = 0;
    m_boundTexture[2] = 0;
    m_initialized = false;
}

bool GlBackend::compileShader(GLenum type, const std::string& source, GLuint& shader, std::string& error)
{
    shader = m_api->createShader(type);
    if (shader == 0)
    {
        error = "glCreateShader failed";
        return false;
    }

    const GLchar* const text = source.c_str();
    const GLint length = static_cast<GLint>(source.size());
    m_api->shaderSource(shader, 1, &text, &length);
    m_api->compileShader(shader);

    GLint status = 0;
    m_api->getShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (status == 0)
    {
        error = shaderLog(*m_api, shader);
        if (error.empty())
        {
            error = "shader compilation failed";
        }
        return false;
    }

    return true;
}

bool GlBackend::linkProgram(GLuint vertexShader, GLuint fragmentShader, GLuint& program, const char* name, std::string& error)
{
    program = m_api->createProgram();
    if (program == 0)
    {
        error = "glCreateProgram failed";
        return false;
    }

    m_api->attachShader(program, vertexShader);
    m_api->attachShader(program, fragmentShader);
    m_api->linkProgram(program);

    GLint status = 0;
    m_api->getProgramiv(program, GL_LINK_STATUS, &status);
    if (status == 0)
    {
        error = std::string(name) + ": " + programLog(*m_api, program);
        return false;
    }

    return true;
}

bool GlBackend::createPrograms(std::string& error)
{
    const std::string vertexPreambleText = vertexPreamble(m_kind);
    const std::string fragmentPreambleText = fragmentPreamble(m_kind);

    if (!compileShader(GL_VERTEX_SHADER, vertexPreambleText + GAME_VERTEX_BODY, m_gameVertexShader, error))
    {
        return false;
    }
    if (!compileShader(GL_FRAGMENT_SHADER, fragmentPreambleText + GAME_FRAGMENT_BODY, m_gameFragmentShader, error))
    {
        return false;
    }
    if (!linkProgram(m_gameVertexShader, m_gameFragmentShader, m_gameProgram, "game program", error))
    {
        return false;
    }

    m_gamePosition = m_api->getAttribLocation(m_gameProgram, "aPosition");
    m_gameTexCoord = m_api->getAttribLocation(m_gameProgram, "aTexCoord");
    m_gameColor = m_api->getAttribLocation(m_gameProgram, "aColor");
    m_gameFog = m_api->getAttribLocation(m_gameProgram, "aFog");
    m_gameMatrix = m_api->getUniformLocation(m_gameProgram, "uMatrix");
    m_gameTextureEnabled = m_api->getUniformLocation(m_gameProgram, "uTextureEnabled");
    m_gameFogEnabled = m_api->getUniformLocation(m_gameProgram, "uFogEnabled");
    m_gameFogColor = m_api->getUniformLocation(m_gameProgram, "uFogColor");

    if (!compileShader(GL_VERTEX_SHADER, vertexPreambleText + DISPLAY_VERTEX_BODY, m_displayVertexShader, error))
    {
        return false;
    }
    if (!compileShader(GL_FRAGMENT_SHADER, fragmentPreambleText + DISPLAY_FRAGMENT_BODY, m_displayFragmentShader, error))
    {
        return false;
    }
    if (!linkProgram(m_displayVertexShader, m_displayFragmentShader, m_displayProgram, "display program", error))
    {
        return false;
    }

    m_displayPosition = m_api->getAttribLocation(m_displayProgram, "aPosition");
    m_displayTexCoord = m_api->getAttribLocation(m_displayProgram, "aTexCoord");
    m_displayGamma = m_api->getUniformLocation(m_displayProgram, "uGamma");

    m_api->useProgram(m_gameProgram);
    m_api->uniform1i(m_api->getUniformLocation(m_gameProgram, "uTextureSampler"), TEXTURE_UNIT);
    m_api->uniform1f(m_gameTextureEnabled, 0.0F);
    m_api->uniform1f(m_gameFogEnabled, 0.0F);
    m_api->uniform3f(m_gameFogColor, 0.0F, 0.0F, 0.0F);

    m_api->useProgram(m_displayProgram);
    m_api->uniform1i(m_api->getUniformLocation(m_displayProgram, "uTextureSampler"), TEXTURE_UNIT);
    m_api->uniform1f(m_displayGamma, 1.0F);

    if (!compileShader(GL_VERTEX_SHADER, vertexPreambleText + OVERLAY_VERTEX_BODY, m_overlayVertexShader, error))
    {
        return false;
    }
    if (!compileShader(GL_FRAGMENT_SHADER, fragmentPreambleText + OVERLAY_FRAGMENT_BODY, m_overlayFragmentShader, error))
    {
        return false;
    }
    if (!linkProgram(m_overlayVertexShader, m_overlayFragmentShader, m_overlayProgram, "overlay program", error))
    {
        return false;
    }

    m_overlayPosition = m_api->getAttribLocation(m_overlayProgram, "aPosition");
    m_overlayTexCoord = m_api->getAttribLocation(m_overlayProgram, "aTexCoord");
    m_overlayColor = m_api->getAttribLocation(m_overlayProgram, "aColor");
    m_overlayTextureEnabled = m_api->getUniformLocation(m_overlayProgram, "uTextureEnabled");
    m_overlayMirrorTexture = m_api->getUniformLocation(m_overlayProgram, "uMirrorSampler");
    m_overlayMirrorMaskTexture = m_api->getUniformLocation(m_overlayProgram, "uMirrorMaskSampler");
    m_overlayMirrorMode = m_api->getUniformLocation(m_overlayProgram, "uMirrorMode");
    m_api->useProgram(m_overlayProgram);
    m_api->uniform1i(m_api->getUniformLocation(m_overlayProgram, "uTextureSampler"), TEXTURE_UNIT);
    m_api->uniform1i(m_overlayMirrorTexture, MIRROR_TEXTURE_UNIT);
    m_api->uniform1i(m_overlayMirrorMaskTexture, MASK_TEXTURE_UNIT);
    m_api->uniform1f(m_overlayTextureEnabled, 0.0F);
    m_api->uniform1f(m_overlayMirrorMode, 0.0F);

    m_api->useProgram(0);
    m_currentProgram = 0;

    return true;
}

bool GlBackend::windowPixels(int& width, int& height) const
{
    width = 0;
    height = 0;
    if (!nfs::app::g_window)
    {
        return false;
    }

    nfs::app::g_window->sizeInPixels(width, height);
    return width > 0 && height > 0;
}

bool GlBackend::syncWindowSize()
{
    int width = 0;
    int height = 0;
    if (!windowPixels(width, height))
    {
        return false;
    }

    m_windowWidth = width;
    m_windowHeight = height;

    const std::int32_t displayMode = nfs::app::g_displayMode.load(std::memory_order_relaxed);
    const bool fixedTarget = displayMode == nfs::app::DISPLAY_MODE_INTEGER_SCALING ||
                             displayMode == nfs::app::DISPLAY_MODE_BILINEAR_640X480;
    const bool anyAspect = displayMode == nfs::app::DISPLAY_MODE_WIDESCREEN;
    int targetWidth = 0;
    int targetHeight = 0;
    if (anyAspect)
    {
        targetWidth = width;
        targetHeight = height;
    }
    else
    {
        targetHeight = fixedTarget ? 480 : std::min(width, height);
        targetWidth = targetHeight * 4 / 3;
    }
    if (targetWidth == m_targetWidth && targetHeight == m_targetHeight &&
        displayMode == m_targetDisplayMode && m_framebuffer != 0)
    {
        return false;
    }

    recreateTarget(targetWidth, targetHeight);
    return true;
}

void GlBackend::destroyMirrorTargets()
{
    for (std::int32_t index = 0; index < MIRROR_TARGET_COUNT; ++index)
    {
        if (m_mirrorDepthBuffers[index] != 0)
        {
            m_api->deleteRenderbuffers(1, &m_mirrorDepthBuffers[index]);
            m_mirrorDepthBuffers[index] = 0;
        }
        if (m_mirrorColorTextures[index] != 0)
        {
            m_api->deleteTextures(1, &m_mirrorColorTextures[index]);
            m_mirrorColorTextures[index] = 0;
        }
        if (m_mirrorFramebuffers[index] != 0)
        {
            m_api->deleteFramebuffers(1, &m_mirrorFramebuffers[index]);
            m_mirrorFramebuffers[index] = 0;
        }
    }
    m_activeTarget = 0;
}

void GlBackend::destroyTarget()
{
    destroyMirrorTargets();
    if (m_depthBuffer != 0)
    {
        m_api->deleteRenderbuffers(1, &m_depthBuffer);
        m_depthBuffer = 0;
    }
    if (m_colorTexture != 0)
    {
        m_api->deleteTextures(1, &m_colorTexture);
        m_colorTexture = 0;
    }
    if (m_framebuffer != 0)
    {
        m_api->deleteFramebuffers(1, &m_framebuffer);
        m_framebuffer = 0;
    }
    m_targetWidth = 0;
    m_targetHeight = 0;
    m_targetDisplayMode = -1;
}

bool GlBackend::checkTarget()
{
    if (m_framebuffer == 0)
    {
        return false;
    }

    return m_api->checkFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

GLuint GlBackend::activeFramebuffer() const
{
    if (m_activeTarget <= 0 || m_activeTarget > MIRROR_TARGET_COUNT)
    {
        return m_framebuffer;
    }
    return m_mirrorFramebuffers[m_activeTarget - 1];
}

float GlBackend::overlayAspectFactor() const
{
    const DisplayRect content = contentRect();
    if (content.width <= 0 || content.height <= 0)
    {
        return 1.0F;
    }
    const float scaleX = static_cast<float>(content.width) / 640.0F;
    const float scaleY = static_cast<float>(content.height) / 480.0F;
    return scaleX / scaleY;
}

bool GlBackend::fullAspectLayout() const
{
    return nfs::app::g_displayMode.load(std::memory_order_relaxed) == nfs::app::DISPLAY_MODE_WIDESCREEN &&
           nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed) &&
           !nfs::app::g_pauseMenuOverlay.load(std::memory_order_relaxed);
}

DisplayRect GlBackend::contentRect() const
{
    if (m_targetWidth <= 0 || m_targetHeight <= 0)
    {
        return DisplayRect{};
    }

    const std::int32_t displayMode = nfs::app::g_displayMode.load(std::memory_order_relaxed);
    const bool fullAspect = fullAspectLayout();
    /* Remember the content layout of the frame being rendered so swap() can
     * publish it to the input thread with the presented frame. */
    m_frameFullAspect = fullAspect;
    if (displayMode == nfs::app::DISPLAY_MODE_WIDESCREEN && !fullAspect)
    {
        return fitDisplayRect(m_targetWidth, m_targetHeight, false);
    }

    return DisplayRect{0, 0, m_targetWidth, m_targetHeight};
}

bool GlBackend::createMirrorTargets(std::int32_t width, std::int32_t height)
{
    for (std::int32_t index = 0; index < MIRROR_TARGET_COUNT; ++index)
    {
        m_api->genFramebuffers(1, &m_mirrorFramebuffers[index]);
        m_api->bindFramebuffer(GL_FRAMEBUFFER, m_mirrorFramebuffers[index]);

        m_api->genTextures(1, &m_mirrorColorTextures[index]);
        bindTextureId(m_mirrorColorTextures[index]);
        m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_api->framebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_mirrorColorTextures[index], 0);
        bindTextureId(0);

        m_api->genRenderbuffers(1, &m_mirrorDepthBuffers[index]);
        m_api->bindRenderbuffer(GL_RENDERBUFFER, m_mirrorDepthBuffers[index]);
        if (m_kind == platform::GlApiKind::Es)
        {
            m_api->renderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, width, height);
        }
        else
        {
            m_api->renderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
        }
        m_api->framebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_mirrorDepthBuffers[index]);
        m_api->bindRenderbuffer(GL_RENDERBUFFER, 0);

        if (m_api->checkFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            std::fprintf(stderr, "video: incomplete mirror framebuffer at %dx%d\n", width, height);
            destroyMirrorTargets();
            m_api->bindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
            return false;
        }
    }
    m_api->bindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
    return true;
}

void GlBackend::recreateTarget(int width, int height)
{
    destroyTarget();

    m_targetWidth = width;
    m_targetHeight = height;
    m_targetDisplayMode = nfs::app::g_displayMode.load(std::memory_order_relaxed);

    m_api->genFramebuffers(1, &m_framebuffer);
    m_api->bindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);

    m_api->genTextures(1, &m_colorTexture);
    bindTextureId(m_colorTexture);
    m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    const GLint magFilter = nfs::app::g_displayMode.load(std::memory_order_relaxed) ==
                                    nfs::app::DISPLAY_MODE_BILINEAR_640X480
                                ? GL_LINEAR
                                : GL_NEAREST;
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, magFilter);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_api->framebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_colorTexture, 0);
    bindTextureId(0);

    m_api->genRenderbuffers(1, &m_depthBuffer);
    m_api->bindRenderbuffer(GL_RENDERBUFFER, m_depthBuffer);
    if (m_kind == platform::GlApiKind::Es)
    {
        m_api->renderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, width, height);
    }
    else
    {
        m_api->renderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
    }
    m_api->framebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_depthBuffer);
    m_api->bindRenderbuffer(GL_RENDERBUFFER, 0);

    if (!checkTarget())
    {
        std::fprintf(stderr, "video: incomplete framebuffer at %dx%d\n", width, height);
        destroyTarget();
        return;
    }
    if (!createMirrorTargets(width, height))
    {
        destroyTarget();
    }
}

void GlBackend::setClip(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY)
{
    m_clipMinX = minX;
    m_clipMinY = minY;
    m_clipMaxX = maxX;
    m_clipMaxY = maxY;
    applyClip();
}

void GlBackend::refreshClipIfStale()
{
    if (m_clipFullAspect != fullAspectLayout() || m_clipTargetWidth != m_targetWidth ||
        m_clipTargetHeight != m_targetHeight)
    {
        applyClip();
    }
}

void GlBackend::applyClip()
{
    const DisplayRect content = contentRect();
    if (m_targetHeight == 0 || content.width <= 0 || content.height <= 0)
    {
        return;
    }

    const std::int32_t minX = m_clipMinX;
    const std::int32_t minY = m_clipMinY;
    const std::int32_t maxX = m_clipMaxX;
    const std::int32_t maxY = m_clipMaxY;

    const float ratioX = static_cast<float>(content.width) / 640.0F;
    const float ratioY = static_cast<float>(content.height) / 480.0F;
    const std::int32_t scaledMinX = static_cast<std::int32_t>(static_cast<float>(minX) * ratioX);
    const std::int32_t scaledMinY = static_cast<std::int32_t>(static_cast<float>(minY) * ratioY);
    const std::int32_t scaledMaxX = static_cast<std::int32_t>(static_cast<float>(maxX) * ratioX + 0.5F);
    const std::int32_t scaledMaxY = static_cast<std::int32_t>(static_cast<float>(maxY) * ratioY + 0.5F);

    const std::int32_t viewX = content.x + scaledMinX;
    const std::int32_t viewY = content.y + scaledMinY;
    const std::int32_t viewWidth = scaledMaxX - scaledMinX;
    const std::int32_t viewHeight = scaledMaxY - scaledMinY;
    const std::int32_t viewportY = m_targetHeight - viewY - viewHeight;

    setViewport(viewX, viewportY, viewWidth, viewHeight);
    setScissor(viewX, viewportY, viewWidth, viewHeight);
    m_api->lineWidth(2.0F * ratioY);

    float matrix[16] = {};
    matrix[0] = 1.0F;
    matrix[5] = 1.0F;
    matrix[10] = 1.0F;
    matrix[15] = 1.0F;

    constexpr float nearPlane = -1.0F;
    constexpr float farPlane = 0.0F;

    const float rightLeft = static_cast<float>(scaledMaxX - scaledMinX);
    const float topBottom = static_cast<float>(scaledMinY - scaledMaxY);
    const float farNear = farPlane - nearPlane;

    matrix[0] = 2.0F / rightLeft;
    matrix[5] = 2.0F / topBottom;
    matrix[10] = -2.0F / farNear;
    matrix[12] = -static_cast<float>(scaledMinX + scaledMaxX) / rightLeft;
    matrix[13] = -static_cast<float>(scaledMaxY + scaledMinY) / topBottom;
    matrix[14] = -(farPlane + nearPlane) / farNear;

    matrix[0] *= ratioX;
    matrix[5] *= ratioY;

    if (m_currentProgram != m_gameProgram)
    {
        m_api->useProgram(m_gameProgram);
        m_currentProgram = m_gameProgram;
    }
    m_api->uniformMatrix4fv(m_gameMatrix, 1, GL_FALSE, matrix);

    m_clipFullAspect = fullAspectLayout();
    m_clipTargetWidth = m_targetWidth;
    m_clipTargetHeight = m_targetHeight;
}

void GlBackend::clear(std::uint32_t color, std::uint8_t alpha, std::uint16_t depth)
{
    const float red = static_cast<float>((color & 0x00FF0000u) >> 16) / 255.0F;
    const float green = static_cast<float>((color & 0x0000FF00u) >> 8) / 255.0F;
    const float blue = static_cast<float>(color & 0x000000FFu) / 255.0F;
    const float clearAlpha = static_cast<float>(alpha) / 255.0F;
    const float clearDepth = static_cast<float>(depth) / 65535.0F;

    auto setClearDepth = [this](float value) {
        if (m_kind == platform::GlApiKind::Es)
        {
            if (m_api->clearDepthf != nullptr)
            {
                m_api->clearDepthf(value);
            }
        }
        else if (m_api->clearDepth != nullptr)
        {
            m_api->clearDepth(static_cast<double>(value));
        }
    };

    const DisplayRect content = contentRect();
    const bool fullTarget = content.width <= 0 || content.height <= 0 ||
                            (content.x == 0 && content.y == 0 && content.width == m_targetWidth &&
                             content.height == m_targetHeight);
    if (fullTarget)
    {
        /* Respect the game's clip window: sub-view clears such as the HUD
         * rear-view mirror must not wipe the rest of the frame. */
        refreshClipIfStale();
        m_api->clearColor(red, green, blue, clearAlpha);
        setClearDepth(clearDepth);
        m_api->clear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
        return;
    }

    const GLint savedScissor[4] = {m_scissor[0], m_scissor[1], m_scissor[2], m_scissor[3]};
    setScissor(0, 0, m_targetWidth, m_targetHeight);
    m_api->clearColor(0.0F, 0.0F, 0.0F, 1.0F);
    setClearDepth(clearDepth);
    m_api->clear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);

    const std::int32_t contentY = m_targetHeight - content.y - content.height;
    setScissor(content.x, contentY, content.width, content.height);
    m_api->clearColor(red, green, blue, clearAlpha);
    m_api->clear(GL_COLOR_BUFFER_BIT);
    setScissor(savedScissor[0], savedScissor[1], savedScissor[2], savedScissor[3]);
}

void GlBackend::setBlend(std::int32_t destinationFactor)
{
    switch (destinationFactor)
    {
    case GR_BLEND_ONE:
        m_blendDestination = GL_ONE;
        break;
    case GR_BLEND_ONE_MINUS_SRC_ALPHA:
        m_blendDestination = GL_ONE_MINUS_SRC_ALPHA;
        break;
    default:
        break;
    }

    m_api->blendFunc(GL_SRC_ALPHA, m_blendDestination);
}

void GlBackend::setDepthMask(bool enabled)
{
    m_depthMask = enabled;
    m_api->depthMask(enabled ? GL_TRUE : GL_FALSE);
}

void GlBackend::setTextureEnabled(bool enabled)
{
    if (m_currentProgram != m_gameProgram)
    {
        m_api->useProgram(m_gameProgram);
        m_currentProgram = m_gameProgram;
    }
    m_api->uniform1f(m_gameTextureEnabled, enabled ? 1.0F : 0.0F);
}

void GlBackend::setFogEnabled(bool enabled)
{
    if (m_currentProgram != m_gameProgram)
    {
        m_api->useProgram(m_gameProgram);
        m_currentProgram = m_gameProgram;
    }
    m_api->uniform1f(m_gameFogEnabled, enabled ? 1.0F : 0.0F);
}

void GlBackend::setFogColor(float red, float green, float blue)
{
    if (m_currentProgram != m_gameProgram)
    {
        m_api->useProgram(m_gameProgram);
        m_currentProgram = m_gameProgram;
    }
    m_api->uniform3f(m_gameFogColor, red, green, blue);
}

void GlBackend::setGamma(float gamma)
{
    m_api->useProgram(m_displayProgram);
    m_api->uniform1f(m_displayGamma, gamma);
    restoreProgram();
}

void GlBackend::bindGameProgram()
{
    m_api->useProgram(m_gameProgram);
    m_currentProgram = m_gameProgram;
    m_gameVertexSource = nullptr;

    m_api->bindFramebuffer(GL_FRAMEBUFFER, activeFramebuffer());
    m_api->enable(GL_DEPTH_TEST);
    m_api->enable(GL_BLEND);
    m_api->blendFunc(GL_SRC_ALPHA, m_blendDestination);
    m_api->depthMask(m_depthMask ? GL_TRUE : GL_FALSE);

    if (m_displayPosition >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_displayPosition));
    }
    if (m_displayTexCoord >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_displayTexCoord));
    }

    if (m_gamePosition >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_gamePosition));
    }
    if (m_gameTexCoord >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_gameTexCoord));
    }
    if (m_gameColor >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_gameColor));
    }
    if (m_gameFog >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_gameFog));
    }
}

void GlBackend::bindDisplayProgram()
{
    m_api->useProgram(m_displayProgram);
    m_currentProgram = m_displayProgram;
    m_gameVertexSource = nullptr;

    m_api->bindFramebuffer(GL_FRAMEBUFFER, 0);
    m_api->disable(GL_DEPTH_TEST);
    m_api->disable(GL_BLEND);

    if (m_gamePosition >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gamePosition));
    }
    if (m_gameTexCoord >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameTexCoord));
    }
    if (m_gameColor >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameColor));
    }
    if (m_gameFog >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameFog));
    }

    if (m_displayPosition >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_displayPosition));
        m_api->vertexAttribPointer(static_cast<GLuint>(m_displayPosition), 2, GL_FLOAT, GL_FALSE, 0, DISPLAY_VERTICES);
    }
    if (m_displayTexCoord >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_displayTexCoord));
        m_api->vertexAttribPointer(static_cast<GLuint>(m_displayTexCoord), 2, GL_FLOAT, GL_FALSE, 0, DISPLAY_TEXTURE_COORDS);
    }
}

void GlBackend::restoreProgram()
{
    m_api->useProgram(m_currentProgram);
}

void GlBackend::setGameVertexPointers(const BatchVertex* vertices)
{
    if (m_gameVertexSource == vertices)
    {
        return;
    }

    const GLsizei stride = static_cast<GLsizei>(sizeof(BatchVertex));
    const auto* base = reinterpret_cast<const std::uint8_t*>(vertices);
    if (m_gamePosition >= 0)
    {
        m_api->vertexAttribPointer(static_cast<GLuint>(m_gamePosition), 3, GL_FLOAT, GL_FALSE, stride, base + offsetof(BatchVertex, x));
    }
    if (m_gameTexCoord >= 0)
    {
        m_api->vertexAttribPointer(static_cast<GLuint>(m_gameTexCoord), 3, GL_FLOAT, GL_FALSE, stride, base + offsetof(BatchVertex, s));
    }
    if (m_gameColor >= 0)
    {
        m_api->vertexAttribPointer(static_cast<GLuint>(m_gameColor), 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, base + offsetof(BatchVertex, r));
    }
    if (m_gameFog >= 0)
    {
        m_api->vertexAttribPointer(static_cast<GLuint>(m_gameFog), 1, GL_UNSIGNED_BYTE, GL_TRUE, stride, base + offsetof(BatchVertex, fog));
    }
    m_gameVertexSource = vertices;
}

void GlBackend::drawTriangles(const BatchVertex* vertices, std::size_t count)
{
    if (!m_initialized || m_framebuffer == 0 || vertices == nullptr || count == 0)
    {
        return;
    }

    if (m_currentProgram != m_gameProgram)
    {
        bindGameProgram();
    }
    refreshClipIfStale();

    setGameVertexPointers(vertices);
    m_api->drawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));
}

void GlBackend::drawLines(const BatchVertex* vertices, std::size_t count)
{
    if (!m_initialized || m_framebuffer == 0 || vertices == nullptr || count == 0)
    {
        return;
    }

    if (m_currentProgram != m_gameProgram)
    {
        bindGameProgram();
    }
    refreshClipIfStale();

    setGameVertexPointers(vertices);
    m_api->drawArrays(GL_LINES, 0, static_cast<GLsizei>(count));
}

void GlBackend::clearUnusedArea(const DisplayRect& display)
{
    if (display.x == 0 && display.y == 0 && display.width == m_windowWidth && display.height == m_windowHeight)
    {
        return;
    }

    /* Clear only the letterbox/pillarbox bars; a full-screen clear would also
     * touch the central region that the display quad overwrites right away. */
    const std::int32_t visibleY = m_windowHeight - display.height - display.y;
    m_api->clearColor(0.0F, 0.0F, 0.0F, 1.0F);

    if (display.x > 0)
    {
        setScissor(0, 0, display.x, m_windowHeight);
        m_api->clear(GL_COLOR_BUFFER_BIT);
    }
    const std::int32_t rightWidth = m_windowWidth - display.width - display.x;
    if (rightWidth > 0)
    {
        setScissor(display.x + display.width, 0, rightWidth, m_windowHeight);
        m_api->clear(GL_COLOR_BUFFER_BIT);
    }
    if (visibleY > 0)
    {
        setScissor(display.x, 0, display.width, visibleY);
        m_api->clear(GL_COLOR_BUFFER_BIT);
    }
    const std::int32_t topHeight = m_windowHeight - visibleY - display.height;
    if (topHeight > 0)
    {
        setScissor(display.x, visibleY + display.height, display.width, topHeight);
        m_api->clear(GL_COLOR_BUFFER_BIT);
    }
}

bool GlBackend::swap()
{
    if (!m_initialized)
    {
        return false;
    }

    const GLint viewport[4] = {m_viewport[0], m_viewport[1], m_viewport[2], m_viewport[3]};
    const GLint scissorBox[4] = {m_scissor[0], m_scissor[1], m_scissor[2], m_scissor[3]};

    int width = 0;
    int height = 0;
    windowPixels(width, height);
    const bool sizeChanged = width != m_windowWidth || height != m_windowHeight;
    m_windowWidth = width;
    m_windowHeight = height;

    bindDisplayProgram();

    const DisplayRect display = displayRectForMode(
        width, height, nfs::app::g_displayMode.load(std::memory_order_relaxed));
    clearUnusedArea(display);

    setViewport(display.x, height - display.height - display.y, display.width, display.height);
    setScissor(display.x, height - display.height - display.y, display.width, display.height);

    bindTextureId(m_colorTexture);
    m_api->drawArrays(GL_TRIANGLE_STRIP, 0, 4);
    bindTextureId(0);

    if (nfs::app::g_window)
    {
        SDL_GL_SwapWindow(nfs::app::g_window->handle());
    }
    nfs::app::g_presentedFullAspect.store(m_frameFullAspect, std::memory_order_release);

    bool resized = false;
    if (sizeChanged || nfs::app::g_windowResized)
    {
        nfs::app::g_windowResized = false;
        resized = syncWindowSize();
    }

    bindGameProgram();

    if (!resized)
    {
        setViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        setScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
    }

    return resized;
}

GLuint GlBackend::acquireTexture(std::uint32_t address)
{
    const std::uint32_t slot = address >> 2;
    if (slot >= m_textureIds.size())
    {
        return 0;
    }

    GLuint& id = m_textureIds[slot];
    if (id == 0)
    {
        m_textureStorage.erase(slot);
        m_api->genTextures(1, &id);
        bindTextureId(id);
        setTextureFiltering();
    }
    else
    {
        bindTextureId(id);
    }

    return id;
}

void GlBackend::setTextureFiltering()
{
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void GlBackend::destroyTextures()
{
    for (GLuint& id : m_textureIds)
    {
        if (id != 0)
        {
            m_api->deleteTextures(1, &id);
            id = 0;
        }
    }
    m_textureIds.clear();
    m_textureStorage.clear();
    m_paletteBuffer.clear();
    m_boundTexture[0] = 0;
    m_boundTexture[1] = 0;
    m_boundTexture[2] = 0;
    m_gameVertexSource = nullptr;
}

void GlBackend::setViewport(GLint x, GLint y, GLsizei width, GLsizei height)
{
    m_viewport[0] = x;
    m_viewport[1] = y;
    m_viewport[2] = width;
    m_viewport[3] = height;
    m_api->viewport(x, y, width, height);
}

void GlBackend::setScissor(GLint x, GLint y, GLsizei width, GLsizei height)
{
    m_scissor[0] = x;
    m_scissor[1] = y;
    m_scissor[2] = width;
    m_scissor[3] = height;
    m_api->scissor(x, y, width, height);
}

void GlBackend::setActiveTextureUnit(std::int32_t unit)
{
    if (m_activeTextureUnit == unit)
    {
        return;
    }
    m_activeTextureUnit = unit;
    m_api->activeTexture(static_cast<GLenum>(GL_TEXTURE0) + static_cast<GLenum>(unit));
}

void GlBackend::bindTextureId(GLuint id)
{
    GLuint& bound = m_boundTexture[static_cast<std::size_t>(m_activeTextureUnit)];
    if (bound == id)
    {
        return;
    }
    bound = id;
    m_api->bindTexture(GL_TEXTURE_2D, id);
}

void GlBackend::uploadTexture(std::uint32_t address, std::int32_t format, std::uint32_t width, std::uint32_t height, const void* data)
{
    if (!m_initialized || width == 0 || height == 0 || width > MAX_TEXTURE_DIMENSION || height > MAX_TEXTURE_DIMENSION)
    {
        return;
    }

    if (acquireTexture(address) == 0)
    {
        return;
    }

    const GLsizei textureWidth = static_cast<GLsizei>(width);
    const GLsizei textureHeight = static_cast<GLsizei>(height);
    switch (format)
    {
    case GR_TEXFMT_RGB_565:
        m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGB, textureWidth, textureHeight, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, data);
        m_textureStorage[address >> 2] = TextureStorage{width, height, format};
        break;
    case GR_TEXFMT_ARGB_1555:
        m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth, textureHeight, 0, GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1, data);
        m_textureStorage[address >> 2] = TextureStorage{width, height, format};
        break;
    case GR_TEXFMT_ARGB_4444:
        m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth, textureHeight, 0, GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, data);
        m_textureStorage[address >> 2] = TextureStorage{width, height, format};
        break;
    default:
        /* Paletted textures get their image when a palette is selected. */
        break;
    }
}

void GlBackend::uploadPalettedTexture(
    std::uint32_t address,
    std::uint32_t width,
    std::uint32_t height,
    const std::uint8_t* indices,
    const std::uint32_t* paletteRgba)
{
    if (!m_initialized || indices == nullptr || paletteRgba == nullptr ||
        width == 0 || height == 0 || width > MAX_TEXTURE_DIMENSION || height > MAX_TEXTURE_DIMENSION)
    {
        return;
    }

    if (acquireTexture(address) == 0)
    {
        return;
    }

    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (m_paletteBuffer.size() < pixelCount)
    {
        m_paletteBuffer.resize(pixelCount);
    }
    for (std::size_t index = 0; index < pixelCount; ++index)
    {
        m_paletteBuffer[index] = paletteRgba[indices[index]];
    }

    const GLsizei textureWidth = static_cast<GLsizei>(width);
    const GLsizei textureHeight = static_cast<GLsizei>(height);
    const std::uint32_t slot = address >> 2;
    const auto found = m_textureStorage.find(slot);
    if (found != m_textureStorage.end() && found->second.format == GR_TEXFMT_P_8 &&
        found->second.width == width && found->second.height == height)
    {
        m_api->texSubImage2D(GL_TEXTURE_2D, 0, 0, 0, textureWidth, textureHeight, GL_RGBA, GL_UNSIGNED_BYTE, m_paletteBuffer.data());
    }
    else
    {
        m_api->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, textureWidth, textureHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, m_paletteBuffer.data());
        m_textureStorage[slot] = TextureStorage{width, height, GR_TEXFMT_P_8};
    }
}

void GlBackend::bindTexture(std::uint32_t address)
{
    if (!m_initialized)
    {
        return;
    }

    const std::uint32_t slot = address >> 2;
    if (slot >= m_textureIds.size() || m_textureIds[slot] == 0)
    {
        bindTextureId(0);
        return;
    }

    bindTextureId(m_textureIds[slot]);
}

std::uint32_t GlBackend::createOverlayTexture(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba)
{
    if (!m_initialized || width == 0 || height == 0 || rgba == nullptr)
    {
        return 0;
    }

    const GLuint previousTexture = m_boundTexture[static_cast<std::size_t>(TEXTURE_UNIT)];

    GLuint id = 0;
    m_api->genTextures(1, &id);
    if (id == 0)
    {
        return 0;
    }
    bindTextureId(id);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_api->texParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_api->texImage2D(
        GL_TEXTURE_2D,
        0,
        GL_RGBA,
        static_cast<GLsizei>(width),
        static_cast<GLsizei>(height),
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        rgba);
    bindTextureId(previousTexture);
    m_overlayTextureIds.push_back(id);
    return static_cast<std::uint32_t>(id);
}

void GlBackend::destroyOverlayTexture(std::uint32_t texture)
{
    if (!m_initialized || texture == 0)
    {
        return;
    }
    const GLuint id = static_cast<GLuint>(texture);
    for (auto it = m_overlayTextureIds.begin(); it != m_overlayTextureIds.end(); ++it)
    {
        if (*it == id)
        {
            m_api->deleteTextures(1, &id);
            for (GLuint& bound : m_boundTexture)
            {
                if (bound == id)
                {
                    bound = 0;
                }
            }
            m_overlayTextureIds.erase(it);
            return;
        }
    }
}

void GlBackend::drawOverlay(std::uint32_t texture, std::uint32_t maskTexture, const OverlayVertex* vertices, std::size_t count, std::int32_t mirrorTarget)
{
    if (!m_initialized || m_framebuffer == 0 || vertices == nullptr || count == 0)
    {
        return;
    }

    refreshClipIfStale();

    const bool mirrored = mirrorTarget >= 0 && mirrorTarget < MIRROR_TARGET_COUNT &&
                          maskTexture != 0 &&
                          m_mirrorFramebuffers[mirrorTarget] != 0 && m_mirrorColorTextures[mirrorTarget] != 0;

    const GLint viewport[4] = {m_viewport[0], m_viewport[1], m_viewport[2], m_viewport[3]};
    const GLint scissorBox[4] = {m_scissor[0], m_scissor[1], m_scissor[2], m_scissor[3]};
    const GLuint previousTexture = m_boundTexture[static_cast<std::size_t>(TEXTURE_UNIT)];
    GLuint previousMirrorTexture = 0;
    GLuint previousMaskTexture = 0;
    if (mirrored)
    {
        setActiveTextureUnit(MIRROR_TEXTURE_UNIT);
        previousMirrorTexture = m_boundTexture[static_cast<std::size_t>(MIRROR_TEXTURE_UNIT)];
        bindTextureId(m_mirrorColorTextures[mirrorTarget]);
        setActiveTextureUnit(MASK_TEXTURE_UNIT);
        previousMaskTexture = m_boundTexture[static_cast<std::size_t>(MASK_TEXTURE_UNIT)];
        bindTextureId(static_cast<GLuint>(maskTexture));
        setActiveTextureUnit(TEXTURE_UNIT);
    }

    m_api->bindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
    m_api->useProgram(m_overlayProgram);
    m_currentProgram = m_overlayProgram;
    m_gameVertexSource = nullptr;

    m_api->disable(GL_DEPTH_TEST);
    m_api->enable(GL_BLEND);
    m_api->blendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    m_api->depthMask(GL_FALSE);

    const DisplayRect content = contentRect();
    setViewport(content.x, m_targetHeight - content.y - content.height, content.width, content.height);
    setScissor(content.x, m_targetHeight - content.y - content.height, content.width, content.height);

    if (m_gamePosition >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gamePosition));
    }
    if (m_gameTexCoord >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameTexCoord));
    }
    if (m_gameColor >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameColor));
    }
    if (m_gameFog >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_gameFog));
    }
    if (m_displayPosition >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_displayPosition));
    }
    if (m_displayTexCoord >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_displayTexCoord));
    }

    if (m_overlayPosition >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_overlayPosition));
        m_api->vertexAttribPointer(static_cast<GLuint>(m_overlayPosition), 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(OverlayVertex)), &vertices[0].x);
    }
    if (m_overlayTexCoord >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_overlayTexCoord));
        m_api->vertexAttribPointer(static_cast<GLuint>(m_overlayTexCoord), 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(OverlayVertex)), &vertices[0].u);
    }
    if (m_overlayColor >= 0)
    {
        m_api->enableVertexAttribArray(static_cast<GLuint>(m_overlayColor));
        m_api->vertexAttribPointer(static_cast<GLuint>(m_overlayColor), 4, GL_UNSIGNED_BYTE, GL_TRUE, static_cast<GLsizei>(sizeof(OverlayVertex)), &vertices[0].r);
    }

    if (texture != 0)
    {
        bindTextureId(static_cast<GLuint>(texture));
        m_api->uniform1f(m_overlayTextureEnabled, 1.0F);
    }
    else
    {
        bindTextureId(m_overlayWhiteTexture);
        m_api->uniform1f(m_overlayTextureEnabled, 0.0F);
    }
    m_api->uniform1f(m_overlayMirrorMode, mirrored ? 1.0F : 0.0F);

    m_api->drawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(count));
    bindTextureId(previousTexture);
    if (mirrored)
    {
        m_api->uniform1f(m_overlayMirrorMode, 0.0F);
        setActiveTextureUnit(MIRROR_TEXTURE_UNIT);
        bindTextureId(previousMirrorTexture);
        setActiveTextureUnit(MASK_TEXTURE_UNIT);
        bindTextureId(previousMaskTexture);
        setActiveTextureUnit(TEXTURE_UNIT);
    }

    if (m_overlayPosition >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_overlayPosition));
    }
    if (m_overlayTexCoord >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_overlayTexCoord));
    }
    if (m_overlayColor >= 0)
    {
        m_api->disableVertexAttribArray(static_cast<GLuint>(m_overlayColor));
    }

    bindGameProgram();
    setViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    setScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
}

void GlBackend::setMirrorTarget(std::int32_t index)
{
    if (!m_initialized || m_framebuffer == 0)
    {
        return;
    }

    const std::int32_t target = (index >= 0 && index < MIRROR_TARGET_COUNT && m_mirrorFramebuffers[index] != 0) ? (index + 1) : 0;
    m_activeTarget = target;
    m_api->bindFramebuffer(GL_FRAMEBUFFER, activeFramebuffer());
    if (target == 0)
    {
        return;
    }

    const GLint scissorBox[4] = {m_scissor[0], m_scissor[1], m_scissor[2], m_scissor[3]};
    setScissor(0, 0, m_targetWidth, m_targetHeight);
    m_api->clearColor(0.0F, 0.0F, 0.0F, 1.0F);
    if (m_kind == platform::GlApiKind::Es)
    {
        if (m_api->clearDepthf != nullptr)
        {
            m_api->clearDepthf(1.0F);
        }
    }
    else if (m_api->clearDepth != nullptr)
    {
        m_api->clearDepth(1.0);
    }
    m_api->depthMask(GL_TRUE);
    m_api->clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    m_api->depthMask(m_depthMask ? GL_TRUE : GL_FALSE);
    setScissor(scissorBox[0], scissorBox[1], scissorBox[2], scissorBox[3]);
    m_currentProgram = 0;
}

std::unique_ptr<IGlideBackend> createGlBackend(std::string& error)
{
    if (!nfs::app::ensureGlContext(error))
    {
        return nullptr;
    }

    return std::make_unique<GlBackend>(nfs::app::g_glContext->api(), nfs::app::g_glContext->kind());
}

}
