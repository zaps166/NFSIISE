#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "glide/glide.hpp"
#include "platform/gl_api.hpp"
#include "platform/gl_context.hpp"

namespace nfs::glide {

/* GL2.0 / GLES2 backend; the shader dialect follows the window's context. */
class GlBackend final : public IGlideBackend
{
public:
    GlBackend(const platform::GlApi& api, platform::GlApiKind kind);

    bool initialize(std::string& error) override;
    void shutdown() override;

    bool syncWindowSize() override;

    void setClip(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY) override;
    void clear(std::uint32_t color, std::uint8_t alpha, std::uint16_t depth) override;
    void setBlend(std::int32_t destinationFactor) override;
    void setDepthMask(bool enabled) override;
    void setTextureEnabled(bool enabled) override;
    void setFogEnabled(bool enabled) override;
    void setFogColor(float red, float green, float blue) override;
    void setGamma(float gamma) override;

    void drawTriangles(const BatchVertex* vertices, std::size_t count) override;
    void drawLines(const BatchVertex* vertices, std::size_t count) override;
    bool swap() override;

    void uploadTexture(std::uint32_t address, std::int32_t format, std::uint32_t width, std::uint32_t height, const void* data) override;
    void uploadPalettedTexture(std::uint32_t address, std::uint32_t width, std::uint32_t height, const std::uint8_t* indices, const std::uint32_t* paletteRgba) override;
    void bindTexture(std::uint32_t address) override;

    std::uint32_t createOverlayTexture(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba) override;
    void destroyOverlayTexture(std::uint32_t texture) override;
    void drawOverlay(std::uint32_t texture, std::uint32_t maskTexture, const OverlayVertex* vertices, std::size_t count, std::int32_t mirrorTarget) override;
    float overlayAspectFactor() const override;
    void setMirrorTarget(std::int32_t index) override;

private:
    bool compileShader(GLenum type, const std::string& source, GLuint& shader, std::string& error);
    bool linkProgram(GLuint vertexShader, GLuint fragmentShader, GLuint& program, const char* name, std::string& error);
    bool createPrograms(std::string& error);

    struct TextureStorage
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::int32_t format = 0;
    };

    GLuint acquireTexture(std::uint32_t address);
    void setTextureFiltering();
    void destroyTextures();
    void setViewport(GLint x, GLint y, GLsizei width, GLsizei height);
    void setScissor(GLint x, GLint y, GLsizei width, GLsizei height);
    void setActiveTextureUnit(std::int32_t unit);
    void bindTextureId(GLuint id);

    void bindGameProgram();
    void bindDisplayProgram();
    void restoreProgram();
    void setGameVertexPointers(const BatchVertex* vertices);

    void recreateTarget(int width, int height);
    void destroyTarget();
    bool checkTarget();
    bool createMirrorTargets(std::int32_t width, std::int32_t height);
    void destroyMirrorTargets();
    GLuint activeFramebuffer() const;

    /* Active logical content rect inside the render target, in top-down FBO
     * pixels. Mode 3 centers a 4:3 rect for menus, loading and the pause menu,
     * and fills the target while a race frame is active. */
    bool fullAspectLayout() const;
    DisplayRect contentRect() const;
    void applyClip();
    void refreshClipIfStale();
    void clearUnusedArea(const DisplayRect& display);
    bool windowPixels(int& width, int& height) const;

    static constexpr std::int32_t TEXTURE_UNIT = 0;
    static constexpr std::int32_t MIRROR_TEXTURE_UNIT = 1;
    static constexpr std::int32_t MASK_TEXTURE_UNIT = 2;
    static constexpr std::int32_t MIRROR_TARGET_COUNT = 2;

    const platform::GlApi* m_api = nullptr;
    platform::GlApiKind m_kind = platform::GlApiKind::Desktop;
    bool m_initialized = false;

    GLuint m_gameVertexShader = 0;
    GLuint m_gameFragmentShader = 0;
    GLuint m_gameProgram = 0;
    GLint m_gamePosition = -1;
    GLint m_gameTexCoord = -1;
    GLint m_gameColor = -1;
    GLint m_gameFog = -1;
    GLint m_gameMatrix = -1;
    GLint m_gameTextureEnabled = -1;
    GLint m_gameFogEnabled = -1;
    GLint m_gameFogColor = -1;

    GLuint m_displayVertexShader = 0;
    GLuint m_displayFragmentShader = 0;
    GLuint m_displayProgram = 0;
    GLint m_displayPosition = -1;
    GLint m_displayTexCoord = -1;
    GLint m_displayGamma = -1;

    GLuint m_overlayVertexShader = 0;
    GLuint m_overlayFragmentShader = 0;
    GLuint m_overlayProgram = 0;
    GLint m_overlayPosition = -1;
    GLint m_overlayTexCoord = -1;
    GLint m_overlayColor = -1;
    GLint m_overlayTextureEnabled = -1;
    GLint m_overlayMirrorTexture = -1;
    GLint m_overlayMirrorMaskTexture = -1;
    GLint m_overlayMirrorMode = -1;

    GLuint m_currentProgram = 0;

    GLuint m_framebuffer = 0;
    GLuint m_colorTexture = 0;
    GLuint m_depthBuffer = 0;
    GLuint m_mirrorFramebuffers[MIRROR_TARGET_COUNT] = {};
    GLuint m_mirrorColorTextures[MIRROR_TARGET_COUNT] = {};
    GLuint m_mirrorDepthBuffers[MIRROR_TARGET_COUNT] = {};
    std::int32_t m_activeTarget = 0;
    std::int32_t m_targetWidth = 0;
    std::int32_t m_targetHeight = 0;
    std::int32_t m_targetDisplayMode = -1;
    std::int32_t m_windowWidth = 0;
    std::int32_t m_windowHeight = 0;
    std::int32_t m_clipMinX = 0;
    std::int32_t m_clipMinY = 0;
    std::int32_t m_clipMaxX = 640;
    std::int32_t m_clipMaxY = 480;
    std::int32_t m_clipTargetWidth = 0;
    std::int32_t m_clipTargetHeight = 0;
    bool m_clipFullAspect = false;
    mutable bool m_frameFullAspect = false;

    bool m_depthMask = true;
    GLenum m_blendDestination = GL_ONE_MINUS_SRC_ALPHA;

    std::vector<GLuint> m_textureIds;
    std::unordered_map<std::uint32_t, TextureStorage> m_textureStorage;
    std::vector<GLuint> m_overlayTextureIds;
    GLuint m_overlayWhiteTexture = 0;
    const BatchVertex* m_gameVertexSource = nullptr;
    std::vector<std::uint32_t> m_paletteBuffer;
    GLint m_viewport[4] = {};
    GLint m_scissor[4] = {};
    std::int32_t m_activeTextureUnit = TEXTURE_UNIT;
    GLuint m_boundTexture[MASK_TEXTURE_UNIT + 1] = {};
};

std::unique_ptr<IGlideBackend> createGlBackend(std::string& error);

}
