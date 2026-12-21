#pragma once

#include <cstdint>

extern "C" {

std::int32_t cockpit_prepare_wrap(
    std::int32_t carIndex,
    std::int32_t speed,
    std::int32_t rpm,
    std::int32_t steering,
    std::int32_t mirrorEnabled,
    std::int32_t cameraMode,
    std::int32_t lookBehind,
    std::int32_t gear,
    std::int32_t unitsFactor,
    std::int32_t rpmMax,
    void* state,
    std::int32_t colorIndex);

std::int32_t cockpit_preload_wrap(std::int32_t carIndex, std::int32_t colorIndex);

std::int32_t cockpit_draw_wrap();

std::int32_t cockpit_mirror_target_wrap(std::int32_t index);

std::int32_t cockpit_adjust_camera_wrap(void* matrix);

}
