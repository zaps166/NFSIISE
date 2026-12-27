#pragma once

#include <array>
#include <cstdint>

namespace nfs::win32 {

/* DirectInput joystick mapping. loadConfig() populates this from [input]. */
struct JoystickConfig
{
    std::array<std::array<std::int32_t, 12>, 2> axes{{
        {{0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0}},
        {{0, 1, 2, 3, 4, 5, 0, 0, 0, 0, 0, 0}},
    }};
    std::array<std::int32_t, 2> escapeButton{-1, -1};
    std::array<std::int32_t, 2> resetButton{-1, -1};
    std::array<std::array<std::int32_t, 4>, 2> dpadButtons{{
        {{-1, -1, -1, -1}},
        {{-1, -1, -1, -1}},
    }};
    bool applyDeadzone{};
    bool disableAxesInMenu{};
};

JoystickConfig& joystickConfig();

/* Releases all DirectInput guest objects and closes SDL joysticks/haptics. */
void shutdownDirectInput();

namespace dinput_detail {

/* Force feedback conversions from the Win32 units to SDL's units. Kept
 * separate so the exact rounding and clamping can be tested. */
std::int16_t convertForce(std::int32_t magnitude);
std::uint32_t convertDuration(std::uint32_t durationMilliseconds);

/* Converts raw accelerometer readings in m/s^2 into three joystick axis
 * values, applying the same display rotation and sign convention as the
 * legacy Android wrapper. */
std::array<std::int16_t, 3> accelerometerAxisValues(const std::array<float, 3>& acceleration, int rotationDegrees);

/* Presentation rect of the 640x480 game frame in SDL window coordinates. */
struct WindowDisplayMapping
{
    float left = 0.0F;
    float top = 0.0F;
    float width = 640.0F;
    float height = 480.0F;
    float windowWidth = 640.0F;
    float windowHeight = 480.0F;
};

WindowDisplayMapping windowDisplayMapping(
    int windowWidth,
    int windowHeight,
    int pixelWidth,
    int pixelHeight,
    int displayMode,
    bool fullAspectFrame);

float windowToGameX(const WindowDisplayMapping& mapping, float windowX);
float windowToGameY(const WindowDisplayMapping& mapping, float windowY);
float gameToWindowX(const WindowDisplayMapping& mapping, float gameX);
float gameToWindowY(const WindowDisplayMapping& mapping, float gameY);
float normalizedDeltaToGameX(const WindowDisplayMapping& mapping, float deltaX);
float normalizedDeltaToGameY(const WindowDisplayMapping& mapping, float deltaY);

}

}
