#include "game/widescreen.hpp"

#include "app/config.hpp"
#include "app/wrapper.hpp"
#include "glide/glide.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace nfs::game {

float widescreenProjectionScale(float windowWidth, float windowHeight)
{
    if (!(windowWidth > 0.0F) || !(windowHeight > 0.0F))
    {
        return 1.0F;
    }

    constexpr float GAME_ASPECT = 4.0F / 3.0F;
    const float aspect = windowWidth / windowHeight;
    if (aspect <= GAME_ASPECT)
    {
        return 1.0F;
    }

    return GAME_ASPECT / aspect;
}

float widescreenVerticalProjectionScale(float windowWidth, float windowHeight)
{
    if (!(windowWidth > 0.0F) || !(windowHeight > 0.0F))
    {
        return 1.0F;
    }

    constexpr float GAME_ASPECT = 4.0F / 3.0F;
    const float aspect = windowWidth / windowHeight;
    if (aspect >= GAME_ASPECT)
    {
        return 1.0F;
    }

    return aspect / GAME_ASPECT;
}

}

extern "C" {

std::int32_t widescreen_scale_wrap(std::int32_t scaleBits)
{
    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) != nfs::app::DISPLAY_MODE_WIDESCREEN ||
        !nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed))
    {
        return scaleBits;
    }

    float scale = 0.0F;
    std::memcpy(&scale, &scaleBits, sizeof(scale));
    scale *= nfs::game::widescreenProjectionScale(
        static_cast<float>(nfs::app::g_windowWidth),
        static_cast<float>(nfs::app::g_windowHeight));
    std::memcpy(&scaleBits, &scale, sizeof(scaleBits));
    return scaleBits;
}

std::int32_t widescreen_scale_y_wrap(std::int32_t scaleBits)
{
    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) != nfs::app::DISPLAY_MODE_WIDESCREEN ||
        !nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed))
    {
        return scaleBits;
    }

    float scale = 0.0F;
    std::memcpy(&scale, &scaleBits, sizeof(scale));
    scale *= nfs::game::widescreenVerticalProjectionScale(
        static_cast<float>(nfs::app::g_windowWidth),
        static_cast<float>(nfs::app::g_windowHeight));
    std::memcpy(&scaleBits, &scale, sizeof(scaleBits));
    return scaleBits;
}

std::int32_t any_aspect_frame_wrap()
{
    nfs::app::g_pauseMenuOverlay.store(false, std::memory_order_relaxed);
    nfs::app::g_fullAspectFrame.store(
        nfs::app::g_displayMode.load(std::memory_order_relaxed) == nfs::app::DISPLAY_MODE_WIDESCREEN,
        std::memory_order_relaxed);
    return 0;
}

std::int32_t any_aspect_frame_end_wrap()
{
    nfs::app::g_pauseMenuOverlay.store(false, std::memory_order_relaxed);
    nfs::app::g_fullAspectFrame.store(false, std::memory_order_relaxed);
    return 0;
}

std::int32_t pause_menu_begin_wrap()
{
    if (nfs::app::g_displayMode.load(std::memory_order_relaxed) == nfs::app::DISPLAY_MODE_WIDESCREEN &&
        nfs::app::g_fullAspectFrame.load(std::memory_order_relaxed))
    {
        /* Flush queued full-aspect HUD geometry before switching to 4:3. */
        nfs::glide::device().flushBatch();
        nfs::app::g_pauseMenuOverlay.store(true, std::memory_order_relaxed);
    }
    return 0;
}

std::int32_t pause_menu_end_wrap()
{
    if (nfs::app::g_pauseMenuOverlay.load(std::memory_order_relaxed))
    {
        /* Flush queued 2D menu geometry while the centered 4:3 layout is active. */
        nfs::glide::device().flushBatch();
        nfs::app::g_pauseMenuOverlay.store(false, std::memory_order_relaxed);
    }
    return 0;
}

}
