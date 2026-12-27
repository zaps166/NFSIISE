#include "glide/glide.hpp"

#include "game/hud.hpp"

#include "abi/guest.hpp"
#include "app/config.hpp"
#include "app/wrapper.hpp"
#include "win32/user32.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace nfs::glide {

namespace {

/* Fog table generator tables, copied from OpenGLIDE. They map the 64-entry
 * Glide table onto the 16-bit w range used by the game's vertices. */
constexpr std::uint32_t FOG_INT_START_END[GR_FOG_TABLE_SIZE + 1] = {
    1, 1, 1, 1, 2, 2, 2, 3, 4, 4, 5, 6, 8, 9, 11, 13, 16, 19, 22, 26, 32, 38, 45, 53,
    64, 76, 90, 107, 128, 152, 181, 215, 256, 304, 362, 430, 512, 608, 724, 861,
    1024, 1217, 1448, 1722, 2048, 2435, 2896, 3444, 4096, 4870, 5792, 6888, 8192,
    9741, 11585, 13777, 16384, 19483, 23170, 27554, 32768, 38967, 46340, 55108, 65536
};

constexpr std::uint32_t FOG_INT_END_MINUS_START[GR_FOG_TABLE_SIZE] = {
    0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 2, 1, 2, 2, 3, 3, 3, 4, 6, 6, 7, 8, 11, 12, 14,
    17, 21, 24, 29, 34, 41, 48, 58, 68, 82, 96, 116, 137, 163, 193, 231, 274, 326,
    387, 461, 548, 652, 774, 922, 1096, 1304, 1549, 1844, 2192, 2607, 3099, 3687,
    4384, 5214, 6199, 7373, 8768, 10428
};

constexpr float FOG_TABLE_INDEX_TO_W[GR_FOG_TABLE_SIZE] = {
    1.000000F, 1.142857F, 1.333333F, 1.600000F,
    2.000000F, 2.285714F, 2.666667F, 3.200000F,
    4.000000F, 4.571429F, 5.333333F, 6.400000F,
    8.000000F, 9.142858F, 10.666667F, 12.800000F,
    16.000000F, 18.285715F, 21.333334F, 25.600000F,
    32.000000F, 36.571430F, 42.666668F, 51.200001F,
    64.000000F, 73.142860F, 85.333336F, 102.400002F,
    128.000000F, 146.285721F, 170.666672F, 204.800003F,
    256.000000F, 292.571442F, 341.333344F, 409.600006F,
    512.000000F, 585.142883F, 682.666687F, 819.200012F,
    1024.000000F, 1170.285767F, 1365.333374F, 1638.400024F,
    2048.000000F, 2340.571533F, 2730.666748F, 3276.800049F,
    4096.000000F, 4681.143066F, 5461.333496F, 6553.600098F,
    8192.000000F, 9362.286133F, 10922.666992F, 13107.200195F,
    16384.000000F, 18724.572266F, 21845.333984F, 26214.400391F,
    32768.000000F, 37449.144531F, 43690.667969F, 52428.800781F
};

struct Color
{
    float r;
    float g;
    float b;
    float a;
};

Color convertColor(std::uint32_t color, std::uint8_t alpha)
{
    Color result;
    result.r = static_cast<float>((color & 0x00FF0000u) >> 16) / 255.0F;
    result.g = static_cast<float>((color & 0x0000FF00u) >> 8) / 255.0F;
    result.b = static_cast<float>(color & 0x000000FFu) / 255.0F;
    result.a = static_cast<float>(alpha) / 255.0F;
    return result;
}

std::uint16_t fogIndex(float oow)
{
    if (!(oow > 0.0F))
    {
        return 0;
    }

    const float w = 1.0F / oow;
    if (w >= 65535.0F)
    {
        return 65535;
    }
    return static_cast<std::uint16_t>(w);
}

}

DisplayRect fitDisplayRect(std::int32_t windowWidth, std::int32_t windowHeight, bool integerScaling)
{
    if (windowWidth <= 0 || windowHeight <= 0)
    {
        return DisplayRect{};
    }

    std::int32_t width = 0;
    std::int32_t height = 0;
    if (integerScaling && windowWidth >= 640 && windowHeight >= 480)
    {
        const std::int32_t scale = std::min(windowWidth / 640, windowHeight / 480);
        width = 640 * scale;
        height = 480 * scale;
    }
    else
    {
        const float widthRatio = static_cast<float>(windowWidth) / 640.0F;
        const float heightRatio = static_cast<float>(windowHeight) / 480.0F;
        const float ratio = std::min(widthRatio, heightRatio);
        width = static_cast<std::int32_t>(640.0F * ratio + 0.5F);
        height = static_cast<std::int32_t>(480.0F * ratio + 0.5F);
    }

    return DisplayRect{
        (windowWidth - width) / 2,
        (windowHeight - height) / 2,
        width,
        height,
    };
}

DisplayRect displayRectForMode(std::int32_t windowWidth, std::int32_t windowHeight, std::int32_t displayMode)
{
    if (displayMode == nfs::app::DISPLAY_MODE_INTEGER_SCALING)
    {
        return fitDisplayRect(windowWidth, windowHeight, true);
    }

    if (displayMode == nfs::app::DISPLAY_MODE_WIDESCREEN)
    {
        if (windowWidth <= 0 || windowHeight <= 0)
        {
            return DisplayRect{};
        }
        return DisplayRect{0, 0, windowWidth, windowHeight};
    }

    return fitDisplayRect(windowWidth, windowHeight, false);
}

std::mutex& deviceMutex()
{
    static std::mutex mutex;
    return mutex;
}

Device& device()
{
    /* Heap-allocate the singleton so the large texture/fog buffers and batch
     * vector do not become multi-megabyte data/bss objects in the executable. */
    static const std::unique_ptr<Device> instance = std::make_unique<Device>();
    return *instance;
}

bool Device::ensureBackend(std::string& error)
{
    if (m_contextSuspended.load(std::memory_order_acquire))
    {
        error = "OpenGL context is suspended";
        return false;
    }

    if (m_backend)
    {
        return true;
    }

    m_backend = createGlBackend(error);
    if (!m_backend)
    {
        return false;
    }

    if (!m_backend->initialize(error))
    {
        m_backend->shutdown();
        m_backend.reset();
        return false;
    }

    if (m_batch.size() != MAX_BATCH_VERTICES)
    {
        m_batch.resize(MAX_BATCH_VERTICES);
    }

    m_backend->syncWindowSize();
    restoreBackendState();
    m_backend->setMirrorTarget(m_mirrorTarget);
    return true;
}

void Device::restoreBackendState()
{
    m_backend->setBlend(m_blendDestination);
    m_backend->setDepthMask(m_depthMask);
    m_backend->setTextureEnabled(m_textureEnabled);
    m_backend->setFogEnabled(m_fogEnabled);
    m_backend->setFogColor(m_fogColor[0], m_fogColor[1], m_fogColor[2]);
    m_backend->setGamma(m_gammaValue);
    m_backend->setClip(m_clipMinX, m_clipMinY, m_clipMaxX, m_clipMaxY);

    for (auto& [address, slot] : m_textureSlots)
    {
        if (slot.width == 0 || slot.height == 0)
        {
            continue;
        }

        if (slot.format == GR_TEXFMT_P_8)
        {
            if (m_paletteValid)
            {
                m_backend->uploadPalettedTexture(
                    address,
                    slot.width,
                    slot.height,
                    m_textureMemory.data() + address,
                    m_paletteRgba.data());
                slot.paletteGeneration = m_paletteGeneration;
            }
            else
            {
                slot.paletteGeneration = PALETTE_NONE;
            }
        }
        else if (slot.format == GR_TEXFMT_RGB_565 ||
                 slot.format == GR_TEXFMT_ARGB_1555 ||
                 slot.format == GR_TEXFMT_ARGB_4444)
        {
            m_backend->uploadTexture(address, slot.format, slot.width, slot.height, m_textureMemory.data() + address);
        }
    }
}

void Device::shutdown()
{
    const std::lock_guard lock(deviceMutex());
    if (m_backend)
    {
        if (!m_contextSuspended.load(std::memory_order_acquire))
        {
            m_backend->shutdown();
        }
        m_backend.reset();
    }

    resetDeviceState();
}

void Device::discardBackend()
{
    m_backend.reset();
    resetDeviceState();
}

void Device::suspendContext()
{
    m_contextSuspended.store(true, std::memory_order_release);
}

void Device::resumeContext()
{
    const std::lock_guard lock(deviceMutex());
    if (!m_contextSuspended.exchange(false, std::memory_order_acq_rel))
    {
        return;
    }

    m_batchVertices = 0;
    if (m_backend)
    {
        m_backend->syncWindowSize();
        restoreBackendState();
        m_backend->setMirrorTarget(m_mirrorTarget);
    }
}

void Device::recreateBackend()
{
    const std::lock_guard lock(deviceMutex());
    /* The old context is already gone; dropping the backend must not issue
     * GL delete calls against the new context. */
    m_backend.reset();
    m_contextSuspended.store(false, std::memory_order_release);
    m_batchVertices = 0;
    m_overlayTextureGeneration.fetch_add(1, std::memory_order_acq_rel);

    std::string error;
    if (!ensureBackend(error))
    {
        std::fprintf(stderr, "video: %s\n", error.c_str());
    }
}

void Device::resetDeviceState()
{
    m_textureSlots.clear();
    m_palette.fill(0);
    m_paletteRgba.fill(0);
    for (PaletteCacheEntry& entry : m_paletteCache)
    {
        entry.generation = 0;
    }
    m_paletteCacheCursor = 0;
    m_paletteValid = false;
    m_paletteGeneration = PALETTE_NONE;
    m_nextPaletteGeneration = 2;
    m_batchVertices = 0;
    m_gammaValue = 1.0F;
    m_blendDestination = GR_BLEND_ONE_MINUS_SRC_ALPHA;
    m_depthMask = true;
    m_textureEnabled = false;
    m_fogEnabled = false;
    m_fogColor = {0.0F, 0.0F, 0.0F};
    m_mirrorTarget = -1;
    m_clipMinX = 0;
    m_clipMinY = 0;
    m_clipMaxX = 640;
    m_clipMaxY = 480;
    m_contextSuspended.store(false, std::memory_order_release);
    m_overlayTextureGeneration.fetch_add(1, std::memory_order_acq_rel);
}

bool Device::winOpen()
{
    const std::lock_guard lock(deviceMutex());
    std::string error;
    if (!ensureBackend(error))
    {
        std::fprintf(stderr, "video: %s\n", error.c_str());
        return false;
    }

    m_backend->syncWindowSize();
    flush();
    setClipState(0, 0, 640, 480);
    return true;
}

void Device::syncWindowSize()
{
    const std::lock_guard lock(deviceMutex());
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->syncWindowSize();
    }
}

void Device::flush()
{
    if (m_batchVertices == 0 || !m_backend)
    {
        return;
    }

    if (m_contextSuspended.load(std::memory_order_acquire))
    {
        m_batchVertices = 0;
        return;
    }

    m_backend->drawTriangles(m_batch.data(), m_batchVertices);
    m_batchVertices = 0;
}

void Device::setClipState(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY)
{
    m_clipMinX = minX;
    m_clipMinY = minY;
    m_clipMaxX = maxX;
    m_clipMaxY = maxY;
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setClip(minX, minY, maxX, maxY);
    }
}

void Device::alphaBlendFunction(std::int32_t rgbDestination)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    m_blendDestination = rgbDestination;
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setBlend(rgbDestination);
    }
}

void Device::alphaCombine(std::int32_t other)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    m_textureEnabled = other == GR_COMBINE_OTHER_TEXTURE;
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setTextureEnabled(m_textureEnabled);
    }
}

void Device::clipWindow(std::int32_t minX, std::int32_t minY, std::int32_t maxX, std::int32_t maxY)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    nfs::game::hudLayoutTransformClip(minX, minY, maxX, maxY);
    setClipState(minX, minY, maxX, maxY);
}

void Device::bufferClear(std::uint32_t color, std::uint8_t alpha, std::uint16_t depth)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->clear(color, alpha, depth);
    }
}

void Device::flushBatch()
{
    const std::lock_guard lock(deviceMutex());
    flush();
}

void Device::bufferSwap()
{
    const std::lock_guard lock(deviceMutex());
    flush();
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }

    if (m_backend->swap())
    {
        setClipState(0, 0, 640, 480);
    }
}

void Device::depthMask(bool mask)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    m_depthMask = mask;
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setDepthMask(mask);
    }
}

void Device::drawTriangle(const GrVertex& first, const GrVertex& second, const GrVertex& third)
{
    const std::lock_guard lock(deviceMutex());
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }

    const GrVertex* vertices[3] = {&first, &second, &third};
    BatchVertex* batch = m_batch.data();
    std::uint32_t count = m_batchVertices;
    for (const GrVertex* vertex : vertices)
    {
        BatchVertex& output = batch[count++];
        output.x = vertex->x - VERTEX_SNAP;
        output.y = vertex->y - VERTEX_SNAP;
        nfs::game::hudLayoutTransformVertex(output.x, output.y);
        output.z = vertex->oow;
        output.s = vertex->tmuvtx[0].sow / 256.0F;
        output.t = vertex->tmuvtx[0].tow / 256.0F;
        output.q = vertex->oow;
        output.r = static_cast<std::uint8_t>(vertex->r);
        output.g = static_cast<std::uint8_t>(vertex->g);
        output.b = static_cast<std::uint8_t>(vertex->b);
        output.a = static_cast<std::uint8_t>(vertex->a);
        output.fog = static_cast<std::uint8_t>(255 - m_fogTable[fogIndex(vertex->oow)]);
    }
    m_batchVertices = count;

    if (m_batchVertices >= MAX_BATCH_VERTICES)
    {
        flush();
    }
}

void Device::drawLine(const GrVertex& first, const GrVertex& second)
{
    const std::lock_guard lock(deviceMutex());
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }

    flush();
    const GrVertex* vertices[2] = {&first, &second};
    BatchVertex* batch = m_batch.data();
    std::uint32_t count = 0;
    for (const GrVertex* vertex : vertices)
    {
        BatchVertex& output = batch[count++];
        output.x = vertex->x - VERTEX_SNAP;
        output.y = vertex->y - VERTEX_SNAP;
        nfs::game::hudLayoutTransformVertex(output.x, output.y);
        output.z = vertex->oow;
        output.s = 0.0F;
        output.t = 0.0F;
        output.q = 1.0F;
        output.r = static_cast<std::uint8_t>(vertex->r);
        output.g = static_cast<std::uint8_t>(vertex->g);
        output.b = static_cast<std::uint8_t>(vertex->b);
        output.a = static_cast<std::uint8_t>(vertex->a);
        output.fog = 255;
    }
    m_backend->drawLines(batch, 2);
    m_batchVertices = 0;
}

void Device::fogColorValue(std::uint32_t color)
{
    const std::lock_guard lock(deviceMutex());
    flush();
    const Color fog = convertColor(color, 255);
    m_fogColor = {fog.r, fog.g, fog.b};
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setFogColor(fog.r, fog.g, fog.b);
    }
}

void Device::fogMode(std::int32_t mode)
{
    const std::lock_guard lock(deviceMutex());
    if (mode == GR_FOG_DISABLE)
    {
        m_fogEnabled = false;
    }
    else if (mode == GR_FOG_WITH_TABLE)
    {
        m_fogEnabled = true;
    }
    else
    {
        return;
    }

    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setFogEnabled(m_fogEnabled);
    }
}

void Device::fogTable(const GrFog* table)
{
    const std::lock_guard lock(deviceMutex());
    if (table == nullptr)
    {
        return;
    }

    std::array<GrFog, GR_FOG_TABLE_SIZE + 1> source{};
    std::memcpy(source.data(), table, GR_FOG_TABLE_SIZE * sizeof(GrFog));
    source[GR_FOG_TABLE_SIZE] = 255;

    for (std::uint32_t index = 0; index < GR_FOG_TABLE_SIZE; ++index)
    {
        for (std::uint32_t value = FOG_INT_START_END[index]; value < FOG_INT_START_END[index + 1]; ++value)
        {
            const std::int32_t delta = static_cast<std::int32_t>(source[index + 1]) - static_cast<std::int32_t>(source[index]);
            const std::uint32_t offset = value - FOG_INT_START_END[index];
            m_fogTable[value] = static_cast<std::uint8_t>(static_cast<std::int32_t>(source[index]) + delta * static_cast<std::int32_t>(offset) / static_cast<std::int32_t>(FOG_INT_END_MINUS_START[index]));
        }
    }
}

void Device::gammaCorrectionValue(float value)
{
    const std::lock_guard lock(deviceMutex());
    if (m_gammaValue == value)
    {
        return;
    }

    m_gammaValue = value;
    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->setGamma(value);
    }
}

void Device::textureDownloadMipMap(std::uint32_t startAddress, const GrTexInfo& info)
{
    const std::lock_guard lock(deviceMutex());
    if (startAddress >= TEXTURE_MEMORY_SIZE)
    {
        return;
    }

    std::uint32_t width = info.width;
    std::uint32_t height = info.height;
    if (width == 0 || height == 0)
    {
        const std::int32_t largeLod = std::clamp(info.largeLod, 0, 8);
        width = static_cast<std::uint32_t>(256 >> largeLod);
        height = width;
    }
    if (width == 0 || height == 0 || width > MAX_TEXTURE_DIMENSION || height > MAX_TEXTURE_DIMENSION)
    {
        return;
    }

    std::uint32_t bytesPerTexel = 0;
    switch (info.format)
    {
    case GR_TEXFMT_P_8:
        bytesPerTexel = 1;
        break;
    case GR_TEXFMT_RGB_565:
    case GR_TEXFMT_ARGB_1555:
    case GR_TEXFMT_ARGB_4444:
        bytesPerTexel = 2;
        break;
    default:
        std::fprintf(stderr, "video: unsupported texture format %d\n", info.format);
        return;
    }

    const std::uint64_t pixelCount = static_cast<std::uint64_t>(width) * static_cast<std::uint64_t>(height);
    const std::uint64_t byteCount = pixelCount * static_cast<std::uint64_t>(bytesPerTexel);
    if (startAddress + byteCount > TEXTURE_MEMORY_SIZE)
    {
        return;
    }

    flush();

    std::uint8_t* destination = m_textureMemory.data() + startAddress;
    const void* source = nfsGuestPtr(info.data);
    if (source == nullptr)
    {
        return;
    }

    const auto* source16 = static_cast<const std::uint16_t*>(source);
    switch (info.format)
    {
    case GR_TEXFMT_ARGB_1555:
        for (std::uint32_t index = 0; index < pixelCount; ++index)
        {
            const std::uint16_t value = source16[index];
            reinterpret_cast<std::uint16_t*>(destination)[index] = static_cast<std::uint16_t>((value << 1) | (value >> 15));
        }
        break;
    case GR_TEXFMT_ARGB_4444:
        for (std::uint32_t index = 0; index < pixelCount; ++index)
        {
            const std::uint16_t value = source16[index];
            reinterpret_cast<std::uint16_t*>(destination)[index] = static_cast<std::uint16_t>((value << 4) | (value >> 12));
        }
        break;
    default:
        std::memcpy(destination, source, static_cast<std::size_t>(byteCount));
        break;
    }

    TextureSlot& slot = m_textureSlots[startAddress];
    slot.width = width;
    slot.height = height;
    slot.format = info.format;
    slot.paletteGeneration = PALETTE_NONE;

    if (m_backend && !m_contextSuspended.load(std::memory_order_acquire))
    {
        m_backend->uploadTexture(startAddress, info.format, width, height, destination);
    }
}

void Device::textureDownloadTable(std::int32_t type, const void* data)
{
    const std::lock_guard lock(deviceMutex());
    if (type != GR_TEXTABLE_PALETTE)
    {
        return;
    }

    const auto* palette = static_cast<const std::uint32_t*>(data);
    if (palette == nullptr)
    {
        m_paletteValid = false;
        m_paletteGeneration = PALETTE_NONE;
        return;
    }

    if (m_paletteValid && std::memcmp(m_palette.data(), palette, sizeof(m_palette)) == 0)
    {
        return;
    }

    PaletteCacheEntry* cacheEntry = nullptr;
    for (PaletteCacheEntry& entry : m_paletteCache)
    {
        if (entry.generation != 0 && entry.source == data)
        {
            cacheEntry = &entry;
            break;
        }
    }

    auto updateRgba = [this]() {
        for (std::size_t index = 0; index < m_palette.size(); ++index)
        {
            const std::uint32_t value = m_palette[index];
            m_paletteRgba[index] = ((value >> 16) & 0x000000FFu) | ((value << 16) & 0x00FF0000u) | (value & 0xFF00FF00u);
        }
    };

    if (cacheEntry != nullptr &&
        std::memcmp(cacheEntry->palette.data(), palette, sizeof(cacheEntry->palette)) == 0)
    {
        std::memcpy(m_palette.data(), palette, sizeof(m_palette));
        m_paletteValid = true;
        m_paletteGeneration = cacheEntry->generation;
        updateRgba();
        return;
    }

    std::memcpy(m_palette.data(), palette, sizeof(m_palette));
    m_paletteValid = true;

    if (m_nextPaletteGeneration == 0)
    {
        m_nextPaletteGeneration = 2;
        m_paletteCacheCursor = 0;
        for (PaletteCacheEntry& entry : m_paletteCache)
        {
            entry.generation = 0;
            entry.source = nullptr;
        }
        for (auto& [address, slot] : m_textureSlots)
        {
            (void)address;
            if (slot.paletteGeneration != PALETTE_NOT_DOWNLOADED)
            {
                slot.paletteGeneration = PALETTE_NONE;
            }
        }
    }

    m_paletteGeneration = m_nextPaletteGeneration++;
    if (cacheEntry == nullptr)
    {
        cacheEntry = &m_paletteCache[m_paletteCacheCursor];
        m_paletteCacheCursor = (m_paletteCacheCursor + 1) % PALETTE_CACHE_SIZE;
    }
    cacheEntry->source = data;
    cacheEntry->palette = m_palette;
    cacheEntry->generation = m_paletteGeneration;
    updateRgba();
}

void Device::textureSource(std::uint32_t startAddress, const GrTexInfo& info)
{
    const std::lock_guard lock(deviceMutex());
    if (startAddress >= TEXTURE_MEMORY_SIZE)
    {
        return;
    }

    flush();

    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }

    bool uploaded = false;
    if (info.format == GR_TEXFMT_P_8 && m_paletteValid)
    {
        const auto found = m_textureSlots.find(startAddress);
        if (found != m_textureSlots.end() && found->second.paletteGeneration != m_paletteGeneration)
        {
            const TextureSlot& slot = found->second;
            m_backend->uploadPalettedTexture(
                startAddress,
                slot.width,
                slot.height,
                m_textureMemory.data() + startAddress,
                m_paletteRgba.data());
            found->second.paletteGeneration = m_paletteGeneration;
            uploaded = true;
        }
    }

    if (!uploaded)
    {
        m_backend->bindTexture(startAddress);
    }
}

std::uint32_t Device::overlayTextureGeneration() const
{
    return m_overlayTextureGeneration.load(std::memory_order_acquire);
}

std::uint32_t Device::createOverlayTexture(std::uint32_t width, std::uint32_t height, const std::uint8_t* rgba)
{
    const std::lock_guard lock(deviceMutex());
    std::string error;
    if (!ensureBackend(error))
    {
        return 0;
    }
    flush();
    return m_backend->createOverlayTexture(width, height, rgba);
}

void Device::destroyOverlayTexture(std::uint32_t texture)
{
    const std::lock_guard lock(deviceMutex());
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }
    flush();
    m_backend->destroyOverlayTexture(texture);
}

void Device::drawOverlay(std::uint32_t texture, std::uint32_t maskTexture, const OverlayVertex* vertices, std::size_t count, std::int32_t mirrorTarget)
{
    const std::lock_guard lock(deviceMutex());
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire) || vertices == nullptr || count == 0)
    {
        return;
    }
    flush();
    m_backend->drawOverlay(texture, maskTexture, vertices, count, mirrorTarget);
}

float Device::overlayAspectFactor() const
{
    const std::lock_guard lock(deviceMutex());
    if (!m_backend)
    {
        return 1.0F;
    }
    return m_backend->overlayAspectFactor();
}

void Device::setMirrorTarget(std::int32_t index)
{
    const std::lock_guard lock(deviceMutex());
    m_mirrorTarget = index;
    if (!m_backend || m_contextSuspended.load(std::memory_order_acquire))
    {
        return;
    }
    flush();
    m_backend->setMirrorTarget(index);
}

}

extern "C" {

std::int32_t grAlphaBlendFunction(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3)
{
    (void)arg0;
    (void)arg2;
    (void)arg3;
    nfs::glide::device().alphaBlendFunction(arg1);
    return 0;
}

std::int32_t grAlphaCombine(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3, std::int32_t arg4)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg4;
    nfs::glide::device().alphaCombine(arg3);
    return 0;
}

std::int32_t grAlphaTestFunction(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grAlphaTestReferenceValue(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grBufferClear(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2)
{
    nfs::glide::device().bufferClear(static_cast<std::uint32_t>(arg0), static_cast<std::uint8_t>(arg1), static_cast<std::uint16_t>(arg2));
    return 0;
}

std::int32_t grBufferSwap(std::int32_t arg0)
{
    (void)arg0;
#ifdef __ANDROID__
    nfs::win32::pumpEvents();
#endif
    nfs::glide::device().bufferSwap();
    return 0;
}

std::int32_t grChromakeyMode(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grChromakeyValue(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grClipWindow(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3)
{
    nfs::glide::device().clipWindow(arg0, arg1, arg2, arg3);
    return 0;
}

std::int32_t grColorCombine(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3, std::int32_t arg4)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    return 0;
}

std::int32_t grCullMode(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grDepthBiasLevel(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grDepthBufferFunction(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grDepthBufferMode(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grDepthMask(std::int32_t arg0)
{
    nfs::glide::device().depthMask(arg0 != 0);
    return 0;
}

std::int32_t grDitherMode(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grDrawLine(void* arg0, void* arg1)
{
    if (arg0 != nullptr && arg1 != nullptr)
    {
        nfs::glide::device().drawLine(*static_cast<const nfs::glide::GrVertex*>(arg0), *static_cast<const nfs::glide::GrVertex*>(arg1));
    }
    return 0;
}

std::int32_t grDrawTriangle(void* arg0, void* arg1, void* arg2)
{
    if (arg0 != nullptr && arg1 != nullptr && arg2 != nullptr)
    {
        nfs::glide::device().drawTriangle(*static_cast<const nfs::glide::GrVertex*>(arg0), *static_cast<const nfs::glide::GrVertex*>(arg1), *static_cast<const nfs::glide::GrVertex*>(arg2));
    }
    return 0;
}

std::int32_t grFogColorValue(std::int32_t arg0)
{
    nfs::glide::device().fogColorValue(static_cast<std::uint32_t>(arg0));
    return 0;
}

std::int32_t grFogMode(std::int32_t arg0)
{
    nfs::glide::device().fogMode(arg0);
    return 0;
}

std::int32_t grFogTable(void* arg0)
{
    nfs::glide::device().fogTable(static_cast<const nfs::glide::GrFog*>(arg0));
    return 0;
}

std::int32_t grGammaCorrectionValue(float arg0)
{
    nfs::glide::device().gammaCorrectionValue(arg0);
    return 0;
}

std::int32_t grGlideInit()
{
    return 0;
}

std::int32_t grGlideShutdown()
{
    nfs::glide::device().shutdown();
    return 0;
}

std::int32_t grRenderBuffer(std::int32_t arg0)
{
    (void)arg0;
    if (nfs::app::g_windowResized)
    {
        nfs::app::g_windowResized = false;
        nfs::glide::device().syncWindowSize();
    }
    return 0;
}

std::int32_t grSstIdle()
{
    return 0;
}

std::int32_t grSstIsBusy()
{
    return 0;
}

std::int32_t grSstQueryHardware(void* arg0)
{
    (void)arg0;
    return 1;
}

std::int32_t grSstSelect(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grSstStatus()
{
    return 0x0FFFF03F;
}

std::int32_t grSstWinClose()
{
    return 0;
}

std::int32_t grSstWinOpen(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3, std::int32_t arg4, std::int32_t arg5, std::int32_t arg6)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
#ifdef __ANDROID__
    nfs::win32::pumpEvents();
#endif
    return nfs::glide::device().winOpen() ? 1 : 0;
}

std::int32_t grTexCalcMemRequired(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3)
{
    (void)arg3;

    if (arg0 <= 0 || arg1 <= 0)
    {
        return 0;
    }

    std::uint64_t bytes = static_cast<std::uint64_t>(static_cast<std::uint32_t>(arg0)) *
                          static_cast<std::uint64_t>(static_cast<std::uint32_t>(arg1));
    if (arg2 != nfs::glide::GR_TEXFMT_P_8)
    {
        bytes *= 2;
    }
    bytes = (bytes + 3U) & ~static_cast<std::uint64_t>(3U);
    if (bytes > static_cast<std::uint64_t>(std::numeric_limits<std::int32_t>::max()))
    {
        return 0;
    }
    return static_cast<std::int32_t>(bytes);
}

std::int32_t grTexClampMode(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    return 0;
}

std::int32_t grTexCombine(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, std::int32_t arg3, std::int32_t arg4, std::int32_t arg5, std::int32_t arg6)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    (void)arg4;
    (void)arg5;
    (void)arg6;
    return 0;
}

std::int32_t grTexCombineFunction(std::int32_t arg0, std::int32_t arg1)
{
    (void)arg0;
    (void)arg1;
    return 0;
}

std::int32_t grTexDownloadMipMap(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, void* arg3)
{
    (void)arg0;
    (void)arg2;

    if (arg3 != nullptr)
    {
        nfs::glide::device().textureDownloadMipMap(static_cast<std::uint32_t>(arg1), *static_cast<const nfs::glide::GrTexInfo*>(arg3));
    }
    return 0;
}

std::int32_t grTexDownloadTable(std::int32_t arg0, std::int32_t arg1, void* arg2)
{
    (void)arg0;
    nfs::glide::device().textureDownloadTable(arg1, arg2);
    return 0;
}

std::int32_t grTexFilterMode(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    return 0;
}

std::int32_t grTexMaxAddress(std::int32_t arg0)
{
    (void)arg0;
    return static_cast<std::int32_t>(nfs::glide::TEXTURE_MEMORY_SIZE);
}

std::int32_t grTexMinAddress(std::int32_t arg0)
{
    (void)arg0;
    return 0;
}

std::int32_t grTexMipMapMode(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2)
{
    (void)arg0;
    (void)arg1;
    (void)arg2;
    return 0;
}

std::int32_t grTexSource(std::int32_t arg0, std::int32_t arg1, std::int32_t arg2, void* arg3)
{
    (void)arg0;
    (void)arg2;

    if (arg3 != nullptr)
    {
        nfs::glide::device().textureSource(static_cast<std::uint32_t>(arg1), *static_cast<const nfs::glide::GrTexInfo*>(arg3));
    }
    return 0;
}

std::int32_t guFogGenerateExp(void* arg0, float arg1)
{
    if (arg0 == nullptr)
    {
        return 0;
    }

    auto* table = static_cast<nfs::glide::GrFog*>(arg0);

    const float depthAtFar = arg1 * nfs::glide::FOG_TABLE_INDEX_TO_W[nfs::glide::GR_FOG_TABLE_SIZE - 1];
    const float scale = 255.0F / (1.0F - std::exp(-depthAtFar));

    for (std::int32_t index = 0; index < nfs::glide::GR_FOG_TABLE_SIZE; ++index)
    {
        const float depth = arg1 * nfs::glide::FOG_TABLE_INDEX_TO_W[index];
        float value = (1.0F - std::exp(-depth)) * scale;
        value = std::clamp(value, 0.0F, 255.0F);
        table[index] = static_cast<nfs::glide::GrFog>(value);
    }

    return 0;
}

}
