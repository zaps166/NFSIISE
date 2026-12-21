#pragma once

#include <cstdint>

namespace nfs::game {

struct ShapeConversion
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bool transparent = false;
};

/* Converts an NFS shape pixmap into a Glide shape buffer at its native
 * dimensions. The destination buffer must have room for the 16-byte shape
 * header plus width * height * 2 bytes. */
ShapeConversion convertGlideShape(
    std::uint8_t* destination,
    const std::uint8_t* source,
    const std::uint8_t* palette,
    bool paletteMode);

}

extern "C" {

std::int32_t convertGlideShape_wrap(
    void* destination,
    void* source,
    void* palette,
    void* transparent,
    std::int32_t paletteMode);

}
