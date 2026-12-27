#pragma once

#include <cstdint>

extern "C" {

/* Display-list layout hooks called around each 2D HUD command. */
std::int32_t hud_node_begin_wrap(
    std::uint32_t nodeAddress,
    std::int32_t originX,
    std::int32_t originY,
    std::int32_t viewIndex,
    std::int32_t splitMode);
std::int32_t hud_node_end_wrap();
std::int32_t hud_start_lights_begin_wrap(std::int32_t splitMode, std::int32_t splitSide);
std::int32_t hud_start_lights_end_wrap();

}

namespace nfs::game {

/* Applies the active HUD layout transform to a logical 640x480 vertex. */
void hudLayoutTransformVertex(float& x, float& y);

/* Transforms a logical clip rectangle with the active HUD layout. */
void hudLayoutTransformClip(std::int32_t& minX, std::int32_t& minY, std::int32_t& maxX, std::int32_t& maxY);

}
