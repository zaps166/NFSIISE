#include "game/widescreen.hpp"

#include "app/config.hpp"
#include "app/wrapper.hpp"

#include <cstdint>
#include <cstring>

namespace nfs::game {

float widescreenEffectiveAspect(float windowWidth, float windowHeight)
{
    if (!(windowWidth > 0.0F) || !(windowHeight > 0.0F))
    {
        return 4.0F / 3.0F;
    }

    constexpr float GAME_ASPECT = 4.0F / 3.0F;
    const float aspect = windowWidth / windowHeight;
    if (aspect <= GAME_ASPECT)
    {
        return GAME_ASPECT;
    }
    return aspect > WIDESCREEN_MAX_ASPECT ? WIDESCREEN_MAX_ASPECT : aspect;
}

float widescreenProjectionScale(float windowWidth, float windowHeight)
{
    if (!(windowWidth > 0.0F) || !(windowHeight > 0.0F))
    {
        return 1.0F;
    }

    constexpr float GAME_ASPECT = 4.0F / 3.0F;
    const float aspect = widescreenEffectiveAspect(windowWidth, windowHeight);
    if (aspect <= GAME_ASPECT)
    {
        return 1.0F;
    }

    return GAME_ASPECT / aspect;
}

}

extern "C" {

std::int32_t widescreen_scale_wrap(std::int32_t scaleBits)
{
    if (nfs::app::g_displayMode != nfs::app::DISPLAY_MODE_WIDESCREEN)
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

}
