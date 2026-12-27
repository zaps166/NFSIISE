#pragma once

#include <array>
#include <cstddef>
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

namespace nfs::game {

/* Transforms and splits a convex cockpit solid quad for the given overlay
 * aspect factor (1 for 4:3). source contains four x/y pairs in winding order;
 * dest receives triangles as six floats each and the return value is the
 * triangle count. Wide layouts split the quad at dashboard panel boundaries. */
std::size_t mapCockpitSolidQuad(
    float overlayAspect,
    const std::array<float, 8>& source,
    std::array<float, 48>& dest);

}
