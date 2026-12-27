#include "game/hud.hpp"

#include "abi/guest.hpp"
#include "app/config.hpp"
#include "app/wrapper.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

struct HudLayoutState
{
    bool active = false;
    bool topBarStretch = false;
    float aspectFactor = 1.0F;
    float scaleX = 1.0F;
    float offsetX = 0.0F;
    float scaleY = 1.0F;
    float offsetY = 0.0F;
};

HudLayoutState g_layout;

constexpr float CENTER_PIVOT = 265.0F;
constexpr float MAP_PANEL_WIDTH = 108.0F;
constexpr float TOP_BAR_WIDTH = 640.0F;
constexpr float TOP_BAR_GAUGE_END = 205.0F;
constexpr float TOP_BAR_TIME_CENTER = 265.0F;
constexpr float TOP_BAR_POS_CENTER = 439.0F;
constexpr float TOP_BAR_LAP_CENTER = 592.0F;

float mapTopBarX(float x, float aspectFactor)
{
    const float inverse = 1.0F / aspectFactor;
    if (x <= TOP_BAR_GAUGE_END)
    {
        return x * inverse;
    }
    const float compressedEnd = TOP_BAR_GAUGE_END * inverse;
    const float sourceSpan = TOP_BAR_WIDTH - TOP_BAR_GAUGE_END;
    const float targetSpan = TOP_BAR_WIDTH - compressedEnd;
    return compressedEnd + (x - TOP_BAR_GAUGE_END) * (targetSpan / sourceSpan);
}

void setAffineX(float aspectFactor, float anchor)
{
    const float inverse = 1.0F / aspectFactor;
    g_layout.active = true;
    g_layout.topBarStretch = false;
    g_layout.scaleX = inverse;
    g_layout.offsetX = anchor * (1.0F - inverse);
}

void setTopBarBackgroundX(float aspectFactor)
{
    g_layout.active = true;
    g_layout.topBarStretch = true;
    g_layout.aspectFactor = aspectFactor;
    g_layout.scaleX = 1.0F;
    g_layout.offsetX = 0.0F;
    g_layout.scaleY = 1.0F;
    g_layout.offsetY = 0.0F;
}

void setTopBarGroupX(float aspectFactor, float originalCenter)
{
    const float inverse = 1.0F / aspectFactor;
    const float mappedCenter = mapTopBarX(originalCenter, aspectFactor);
    g_layout.active = true;
    g_layout.topBarStretch = false;
    g_layout.scaleX = inverse;
    g_layout.offsetX = mappedCenter - originalCenter * inverse;
    g_layout.scaleY = 1.0F;
    g_layout.offsetY = 0.0F;
}

void setAffineY(float aspectFactor, float anchorY)
{
    g_layout.active = true;
    g_layout.topBarStretch = false;
    g_layout.scaleY = aspectFactor;
    g_layout.offsetY = anchorY * (1.0F - aspectFactor);
}

template <typename T>
T readGuest(const std::uint8_t* bytes, std::size_t offset)
{
    T value{};
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

bool nodeBounds(
    const std::uint8_t* bytes,
    std::uint32_t type,
    std::int32_t& minX,
    std::int32_t& maxX,
    std::int32_t& minY,
    std::int32_t& maxY)
{
    if (type == 0x14 || type == 0x15 || type == 0x1E)
    {
        minX = readGuest<std::int32_t>(bytes, 8);
        minY = readGuest<std::int32_t>(bytes, 12);
        maxX = minX + readGuest<std::int32_t>(bytes, 16);
        maxY = minY + readGuest<std::int32_t>(bytes, 20);
        return true;
    }
    if (type == 0x13 || type == 0x1D || type == 0x21)
    {
        std::int32_t xs[4] = {};
        std::int32_t ys[4] = {};
        for (std::size_t index = 0; index < 4; ++index)
        {
            xs[index] = readGuest<std::int32_t>(bytes, 8 + index * 8);
            ys[index] = readGuest<std::int32_t>(bytes, 12 + index * 8);
        }
        minX = *std::min_element(std::begin(xs), std::end(xs));
        maxX = *std::max_element(std::begin(xs), std::end(xs));
        minY = *std::min_element(std::begin(ys), std::end(ys));
        maxY = *std::max_element(std::begin(ys), std::end(ys));
        return true;
    }
    if (type == 0x12)
    {
        const auto x1 = readGuest<std::uint16_t>(bytes, 8);
        const auto y1 = readGuest<std::uint16_t>(bytes, 10);
        const auto x2 = readGuest<std::uint16_t>(bytes, 12);
        const auto y2 = readGuest<std::uint16_t>(bytes, 14);
        minX = static_cast<std::int32_t>(std::min(x1, x2));
        maxX = static_cast<std::int32_t>(std::max(x1, x2));
        minY = static_cast<std::int32_t>(std::min(y1, y2));
        maxY = static_cast<std::int32_t>(std::max(y1, y2));
        return true;
    }
    return false;
}

bool isTopBarBackground(
    std::uint32_t type,
    std::int32_t minX,
    std::int32_t maxX,
    std::int32_t localMinY,
    std::int32_t localMaxY)
{
    if (localMaxY > 75)
    {
        return false;
    }
    if (type == 0x12)
    {
        return true;
    }
    if (type == 0x1D)
    {
        /* Top-bar panels/bevels span the bar, sit on its top/bottom edges,
         * or are thin highlight strips. Gauge widgets and slash separators
         * are compact foreground quads inside the bar. */
        return maxX - minX > 80 || localMaxY - localMinY <= 3 ||
               localMinY == 0 || localMaxY >= 69;
    }
    return false;
}

void classifyHudNode(const std::uint8_t* bytes, std::uint32_t type, float aspectFactor, bool splitMode)
{
    std::int32_t minX = 0;
    std::int32_t maxX = 0;
    std::int32_t minY = 0;
    std::int32_t maxY = 0;
    if (!nodeBounds(bytes, type, minX, maxX, minY, maxY))
    {
        return;
    }

    /* The rear-view mirror frame must stay aligned with the separately
     * rendered mirror viewport, which keeps the legacy stretched layout. */
    if (minX >= 480 && minY >= 35 && maxY <= 120)
    {
        return;
    }

    if (aspectFactor < 0.9999F)
    {
        const float centerY = (static_cast<float>(minY) + static_cast<float>(maxY)) * 0.5F;
        if (splitMode)
        {
            const bool second = centerY >= 240.0F;
            const float viewportTop = second ? 240.0F : 0.0F;
            const float viewportBottom = viewportTop + 240.0F;
            const float localCenter = centerY - viewportTop;
            setAffineY(aspectFactor, localCenter < 120.0F ? viewportTop : viewportBottom);
        }
        else
        {
            setAffineY(aspectFactor, centerY < 240.0F ? 0.0F : 480.0F);
        }
        return;
    }

    const float centerY = (static_cast<float>(minY) + static_cast<float>(maxY)) * 0.5F;
    const std::int32_t viewportTop = splitMode && centerY >= 240.0F ? 240 : 0;
    const std::int32_t localMinY = minY - viewportTop;
    const std::int32_t localMaxY = maxY - viewportTop;
    if (localMaxY <= 100)
    {
        if (isTopBarBackground(type, minX, maxX, localMinY, localMaxY))
        {
            /* The gauge section keeps its original 4:3 layout. The remaining
             * top bar stretches, creating extra empty field around the time,
             * position and lap widgets while their proportions stay intact. */
            setTopBarBackgroundX(aspectFactor);
            return;
        }
        const float center = (static_cast<float>(minX) + static_cast<float>(maxX)) * 0.5F;
        if (center < 180.0F)
        {
            setTopBarGroupX(aspectFactor, 0.0F);
        }
        else if (center < 380.0F)
        {
            setTopBarGroupX(aspectFactor, TOP_BAR_TIME_CENTER);
        }
        else if (center < 520.0F)
        {
            setTopBarGroupX(aspectFactor, TOP_BAR_POS_CENTER);
        }
        else
        {
            setTopBarGroupX(aspectFactor, TOP_BAR_LAP_CENTER);
        }
        return;
    }

    if (type == 0x14 || type == 0x15 || type == 0x1E)
    {
        const float center = (static_cast<float>(minX) + static_cast<float>(maxX)) * 0.5F;
        if (center < 180.0F)
        {
            setAffineX(aspectFactor, 0.0F);
        }
        else if (center > 380.0F)
        {
            setAffineX(aspectFactor, 640.0F);
        }
        else
        {
            setAffineX(aspectFactor, CENTER_PIVOT);
        }
        return;
    }

    const float center = (static_cast<float>(minX) + static_cast<float>(maxX)) * 0.5F;
    if (center < 320.0F)
    {
        setAffineX(aspectFactor, 0.0F);
    }
    else
    {
        setAffineX(aspectFactor, 640.0F);
    }
}

}

namespace nfs::game {

void hudLayoutTransformVertex(float& x, float& y)
{
    if (g_layout.active)
    {
        if (g_layout.topBarStretch)
        {
            x = mapTopBarX(x, g_layout.aspectFactor);
        }
        else
        {
            x = x * g_layout.scaleX + g_layout.offsetX;
        }
        y = y * g_layout.scaleY + g_layout.offsetY;
    }
}

void hudLayoutTransformClip(std::int32_t& minX, std::int32_t& minY, std::int32_t& maxX, std::int32_t& maxY)
{
    if (!g_layout.active)
    {
        return;
    }
    float left = 0.0F;
    float right = 0.0F;
    if (g_layout.topBarStretch)
    {
        left = mapTopBarX(static_cast<float>(minX), g_layout.aspectFactor);
        right = mapTopBarX(static_cast<float>(maxX), g_layout.aspectFactor);
    }
    else
    {
        left = static_cast<float>(minX) * g_layout.scaleX + g_layout.offsetX;
        right = static_cast<float>(maxX) * g_layout.scaleX + g_layout.offsetX;
    }
    const float top = static_cast<float>(minY) * g_layout.scaleY + g_layout.offsetY;
    const float bottom = static_cast<float>(maxY) * g_layout.scaleY + g_layout.offsetY;
    minX = static_cast<std::int32_t>(std::lround(left));
    maxX = static_cast<std::int32_t>(std::lround(right));
    minY = static_cast<std::int32_t>(std::lround(top));
    maxY = static_cast<std::int32_t>(std::lround(bottom));
    if (maxX < minX)
    {
        std::swap(minX, maxX);
    }
    if (maxY < minY)
    {
        std::swap(minY, maxY);
    }
}

}

extern "C" {

std::int32_t hud_node_begin_wrap(
    std::uint32_t nodeAddress,
    std::int32_t originX,
    std::int32_t originY,
    std::int32_t viewIndex,
    std::int32_t splitMode)
{
    g_layout = HudLayoutState{};
    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) != nfs::app::DISPLAY_MODE_WIDESCREEN ||
        !nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed))
    {
        return 0;
    }
    if (nfs::app::g_windowWidth <= 0 || nfs::app::g_windowHeight <= 0)
    {
        return 0;
    }

    const float scaleX = static_cast<float>(nfs::app::g_windowWidth) / 640.0F;
    const float scaleY = static_cast<float>(nfs::app::g_windowHeight) / 480.0F;
    const float aspectFactor = scaleX / scaleY;
    if (aspectFactor > 0.9999F && aspectFactor < 1.0001F)
    {
        return 0;
    }

    const auto* bytes = static_cast<const std::uint8_t*>(nfsGuestPtr(nodeAddress));
    if (bytes == nullptr)
    {
        return 0;
    }
    const auto type = readGuest<std::uint32_t>(bytes, 4);

    if (viewIndex == 3)
    {
        if (type == 0x12 || type == 0x13 || type == 0x14 || type == 0x15 || type == 0x18 ||
            type == 0x1D || type == 0x1E || type == 0x21)
        {
            if (aspectFactor > 1.0F)
            {
                setAffineX(aspectFactor, static_cast<float>(originX) + MAP_PANEL_WIDTH);
            }
            else
            {
                const bool second = splitMode && originY >= 240;
                const float viewportTop = second ? 240.0F : 0.0F;
                setAffineY(aspectFactor, viewportTop + 240.0F);
            }
        }
        return 0;
    }
    if (viewIndex == 2)
    {
        classifyHudNode(bytes, type, aspectFactor, splitMode != 0);
    }
    return 0;
}

std::int32_t hud_node_end_wrap()
{
    g_layout = HudLayoutState{};
    return 0;
}

std::int32_t hud_start_lights_begin_wrap(std::int32_t splitMode, std::int32_t splitSide)
{
    g_layout = HudLayoutState{};
    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) != nfs::app::DISPLAY_MODE_WIDESCREEN ||
        !nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed) ||
        nfs::app::g_windowWidth <= 0 || nfs::app::g_windowHeight <= 0)
    {
        return 0;
    }

    const float scaleX = static_cast<float>(nfs::app::g_windowWidth) / 640.0F;
    const float scaleY = static_cast<float>(nfs::app::g_windowHeight) / 480.0F;
    const float aspectFactor = scaleX / scaleY;
    if (aspectFactor > 0.9999F && aspectFactor < 1.0001F)
    {
        return 0;
    }

    g_layout.active = true;
    if (aspectFactor > 1.0F)
    {
        const float inverse = 1.0F / aspectFactor;
        g_layout.scaleX = inverse;
        g_layout.offsetX = 320.0F * (1.0F - inverse);
    }
    else
    {
        const float viewportTop = splitMode != 0 && splitSide != 0 ? 240.0F : 0.0F;
        g_layout.scaleY = aspectFactor;
        g_layout.offsetY = viewportTop * (1.0F - aspectFactor);
    }
    return 0;
}

std::int32_t hud_start_lights_end_wrap()
{
    g_layout = HudLayoutState{};
    return 0;
}

}
