#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "glide/glide_types.hpp"

namespace nfs::glide {

/* One entry of the triangle batch. The frontend converts the Glide vertex
 * into this interleaved form; the backend owns the GL attribute layout. */
struct BatchVertex
{
    float x;
    float y;
    float z;
    float s;
    float t;
    float q;
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t a;
    std::uint8_t fog;
    std::uint8_t padding[3];
};
static_assert(sizeof(BatchVertex) == 32);

struct DisplayRect
{
    std::int32_t x;
    std::int32_t y;
    std::int32_t width;
    std::int32_t height;
};

/* Direct 2D overlay vertex in the game's 640x480 pixel space. Overlay drawing
 * bypasses the Glide batching path and is used by native C++ UI such as the
 * cockpit. */
struct OverlayVertex
{
    float x;
    float y;
    float u;
    float v;
    std::uint8_t r;
    std::uint8_t g;
    std::uint8_t b;
    std::uint8_t a;
};

/* Fits the 640x480 game frame into the window, always preserving 4:3. When
 * integerScaling is true, scales by the largest integer factor that fits
 * (falling back to aspect fit only when the window is smaller than 640x480). */
DisplayRect fitDisplayRect(std::int32_t windowWidth, std::int32_t windowHeight, bool integerScaling);

/* Computes the presented 640x480 game rect in window pixels for the given
 * Graphics Options display mode. Mode 3 fills the whole window; its render
 * target keeps the window aspect and centers 4:3 menu content inside that
 * target. */
DisplayRect displayRectForMode(std::int32_t windowWidth, std::int32_t windowHeight, std::int32_t displayMode);

/* Everything the Glide frontend needs from a rendering backend. Only state
 * changes and batch submission cross this boundary, never single vertices. */
class IGlideBackend
{
public:
    virtual ~IGlideBackend() = default;

    virtual bool initialize(std::string& error) = 0;
    virtual void shutdown() = 0;

    /* Matches the window drawable size and rebuilds the render target when its
     * size changes. Modes 0/1 keep a fixed 480-line 4:3 target; mode 2 follows
     * the window's shorter edge at 4:3; mode 3 matches the full window aspect.
     * Returns true when the target was recreated. */
    virtual bool syncWindowSize() = 0;

    virtual void setClip(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY) = 0;
    virtual void clear(std::uint32_t color, std::uint8_t alpha, std::uint16_t depth) = 0;
    virtual void setBlend(std::int32_t destinationFactor) = 0;
    virtual void setDepthMask(bool enabled) = 0;
    virtual void setTextureEnabled(bool enabled) = 0;
    virtual void setFogEnabled(bool enabled) = 0;
    virtual void setFogColor(float red, float green, float blue) = 0;
    virtual void setGamma(float gamma) = 0;

    virtual void drawTriangles(const BatchVertex* vertices, std::size_t count) = 0;
    virtual void drawLines(const BatchVertex* vertices, std::size_t count) = 0;

    /* Presents the framebuffer and restores the game state. Returns true when
     * the window size changed during the swap. */
    virtual bool swap() = 0;

    virtual void uploadTexture(std::uint32_t address, std::int32_t format, std::uint32_t width, std::uint32_t height, const void* data) = 0;
    virtual void uploadPalettedTexture(std::uint32_t address, std::uint32_t width, std::uint32_t height, const std::uint8_t* indices, const std::uint32_t* paletteRgba) = 0;
    virtual void bindTexture(std::uint32_t address) = 0;

    virtual std::uint32_t createOverlayTexture(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba) = 0;
    virtual void destroyOverlayTexture(std::uint32_t texture) = 0;
    virtual void drawOverlay(std::uint32_t texture, std::uint32_t maskTexture, const OverlayVertex* vertices, std::size_t count, std::int32_t mirrorTarget) = 0;
    /* Horizontal aspect factor of the overlay content rect relative to 4:3:
     * ratioX / ratioY (1 in 4:3 modes, >1 on wide mode 3, <1 on tall). */
    virtual float overlayAspectFactor() const = 0;

    /* Routes the following Glide scene draws to an auxiliary target so the
     * cockpit overlay can sample the mirror image through the mirror frame
     * shape. A negative index restores the main render target. */
    virtual void setMirrorTarget(std::int32_t index) = 0;
};

std::unique_ptr<IGlideBackend> createGlBackend(std::string& error);

/* Serializes Device calls and GL context teardown across guest threads. */
std::mutex& deviceMutex();

/* Shared Glide state: texture memory, palette, fog table and the triangle
 * batch. The GL backend only sees finished batches. */
class Device
{
public:
    Device() = default;
    ~Device() = default;

    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    void shutdown();
    /* Drops backend state without issuing GL cleanup. The GL context is then
     * destroyed (releasing its objects) or is already unusable. Caller must
     * hold deviceMutex(). */
    void discardBackend();
    /* Rebuilds the GL backend and uploads cached textures after a context loss. */
    void recreateBackend();

    bool winOpen();
    /* Recreates the render target when the window size or display mode changed. */
    void syncWindowSize();

    /* Android pauses GL work while the activity is in the background and
     * restores cached backend state when the context becomes current again. */
    void suspendContext();
    void resumeContext();

    void alphaBlendFunction(std::int32_t rgbDestination);
    void alphaCombine(std::int32_t other);
    void clipWindow(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY);
    void bufferClear(std::uint32_t color, std::uint8_t alpha, std::uint16_t depth);
    void bufferSwap();
    void flushBatch();
    void depthMask(bool mask);
    void drawLine(const GrVertex& first, const GrVertex& second);
    void drawTriangle(const GrVertex& first, const GrVertex& second, const GrVertex& third);
    void fogColorValue(std::uint32_t color);
    void fogMode(std::int32_t mode);
    void fogTable(const GrFog* table);
    void gammaCorrectionValue(float value);
    void textureDownloadMipMap(std::uint32_t startAddress, const GrTexInfo& info);
    void textureDownloadTable(std::int32_t type, const void* data);
    void textureSource(std::uint32_t startAddress, const GrTexInfo& info);

    std::uint32_t overlayTextureGeneration() const;
    std::uint32_t createOverlayTexture(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba);
    void destroyOverlayTexture(std::uint32_t texture);
    void drawOverlay(std::uint32_t texture, std::uint32_t maskTexture, const OverlayVertex* vertices, std::size_t count, std::int32_t mirrorTarget);
    float overlayAspectFactor() const;
    void setMirrorTarget(std::int32_t index);

private:
    struct TextureSlot
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::int32_t format = 0;
        std::uint32_t paletteGeneration = 0;
    };

    struct PaletteCacheEntry
    {
        const void* source = nullptr;
        std::array<std::uint32_t, 256> palette{};
        std::uint32_t generation = 0;
    };

    bool ensureBackend(std::string& error);
    void restoreBackendState();
    void flush();
    void setClipState(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY);
    void resetDeviceState();

    static constexpr std::uint32_t PALETTE_NOT_DOWNLOADED = 0;
    static constexpr std::uint32_t PALETTE_NONE = 1;
    static constexpr std::size_t PALETTE_CACHE_SIZE = 256;
    /* Keeps the batch cache-friendly without a large transient vertex buffer. */
    static constexpr std::uint32_t MAX_TRIANGLES = 0x1000;
    static constexpr std::uint32_t MAX_BATCH_VERTICES = MAX_TRIANGLES * 3;
    static constexpr float VERTEX_SNAP = 0x0C0000;
    static constexpr float NEAR_PLANE = -1.0F;
    static constexpr float FAR_PLANE = 0.0F;

    std::unique_ptr<IGlideBackend> m_backend;

    std::unordered_map<std::uint32_t, TextureSlot> m_textureSlots;
    std::array<std::uint8_t, TEXTURE_MEMORY_SIZE> m_textureMemory{};
    std::array<std::uint8_t, 0x10000> m_fogTable{};
    std::array<std::uint32_t, 256> m_palette{};
    std::array<std::uint32_t, 256> m_paletteRgba{};
    std::array<PaletteCacheEntry, PALETTE_CACHE_SIZE> m_paletteCache{};
    std::size_t m_paletteCacheCursor = 0;
    bool m_paletteValid = false;
    std::uint32_t m_paletteGeneration = PALETTE_NONE;
    std::uint32_t m_nextPaletteGeneration = 2;

    std::vector<BatchVertex> m_batch;
    std::uint32_t m_batchVertices = 0;

    std::atomic<std::uint32_t> m_overlayTextureGeneration{1};
    std::atomic<bool> m_contextSuspended{false};
    float m_gammaValue = 1.0F;
    std::int32_t m_blendDestination = GR_BLEND_ONE_MINUS_SRC_ALPHA;
    bool m_depthMask = true;
    bool m_textureEnabled = false;
    bool m_fogEnabled = false;
    std::array<float, 3> m_fogColor{0.0F, 0.0F, 0.0F};
    std::int32_t m_mirrorTarget = -1;
    std::int32_t m_clipMinX = 0;
    std::int32_t m_clipMinY = 0;
    std::int32_t m_clipMaxX = 640;
    std::int32_t m_clipMaxY = 480;
};

Device& device();

}
