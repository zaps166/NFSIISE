#include "game/texture.hpp"

#include <cstddef>
#include <cstdint>

namespace nfs::game {

namespace {

constexpr std::size_t SHAPE_HEADER_SIZE = 0x10;
constexpr std::uint16_t TRANSPARENT_KEY_16 = 0x07C0;
constexpr std::uint8_t TRANSPARENT_INDEX = 0xFF;
constexpr std::uint32_t TRANSPARENT_KEY_32A = 0xFF00F800u;
constexpr std::uint32_t TRANSPARENT_KEY_32B = 0xFF00FB00u;

std::uint16_t read16(const std::uint8_t* data)
{
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(data[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(data[1]) << 8));
}

std::uint32_t read32(const std::uint8_t* data)
{
    return static_cast<std::uint32_t>(data[0]) |
           (static_cast<std::uint32_t>(data[1]) << 8) |
           (static_cast<std::uint32_t>(data[2]) << 16) |
           (static_cast<std::uint32_t>(data[3]) << 24);
}

void write16(std::uint8_t* data, std::uint16_t value)
{
    data[0] = static_cast<std::uint8_t>(value & 0x00FFu);
    data[1] = static_cast<std::uint8_t>((value >> 8) & 0x00FFu);
}

/* Converts the default 16-bit shape format (RGB555 with a colour key) to the
 * 16-bit Glide format used by the original renderer. */
bool convert16Bit(const std::uint8_t* source, std::uint8_t* destination, std::uint32_t pixelCount)
{
    bool transparent = false;
    for (std::uint32_t index = 0; index < pixelCount; ++index)
    {
        const std::uint16_t value = read16(source + static_cast<std::size_t>(index) * 2);
        std::uint16_t output = 0;
        if (value == TRANSPARENT_KEY_16)
        {
            transparent = true;
        }
        else
        {
            const std::uint16_t red = static_cast<std::uint16_t>((value >> 11) & 0x1Fu);
            const std::uint16_t green = static_cast<std::uint16_t>((value >> 6) & 0x1Fu);
            const std::uint16_t blue = static_cast<std::uint16_t>(value & 0x1Fu);
            output = static_cast<std::uint16_t>(
                0x8000u |
                (static_cast<std::uint32_t>(red) << 10) |
                (static_cast<std::uint32_t>(green) << 5) |
                static_cast<std::uint32_t>(blue));
        }
        write16(destination + static_cast<std::size_t>(index) * 2, output);
    }
    return transparent;
}

/* Converts 32-bit ARGB shapes to the 16-bit nibble format expected by Glide. */
bool convert32Bit(const std::uint8_t* source, std::uint8_t* destination, std::uint32_t pixelCount)
{
    bool transparent = false;
    for (std::uint32_t index = 0; index < pixelCount; ++index)
    {
        const std::uint32_t value = read32(source + static_cast<std::size_t>(index) * 4);
        std::uint16_t output = 0;
        if (value == 0)
        {
            output = 0xF000u;
        }
        else if (value == TRANSPARENT_KEY_32A || value == TRANSPARENT_KEY_32B)
        {
            transparent = true;
        }
        else
        {
            const std::uint16_t alpha = static_cast<std::uint16_t>((value >> 28) & 0xFu);
            const std::uint16_t red = static_cast<std::uint16_t>((value >> 20) & 0xFu);
            const std::uint16_t green = static_cast<std::uint16_t>((value >> 12) & 0xFu);
            const std::uint16_t blue = static_cast<std::uint16_t>((value >> 4) & 0xFu);
            output = static_cast<std::uint16_t>((alpha << 12) | (red << 8) | (green << 4) | blue);
        }
        write16(destination + static_cast<std::size_t>(index) * 2, output);
    }
    return transparent;
}

bool convert8BitIndices(const std::uint8_t* source, std::uint8_t* destination, std::uint32_t pixelCount)
{
    bool transparent = false;
    for (std::uint32_t index = 0; index < pixelCount; ++index)
    {
        const std::uint8_t value = source[index];
        if (value == TRANSPARENT_INDEX)
        {
            transparent = true;
        }
        destination[index] = value;
    }
    return transparent;
}

/* Converts an 8-bit paletted shape to the same 16-bit format as the default
 * path. Palette entries are stored as B, G, R, unused bytes. */
bool convert8BitPalette(const std::uint8_t* source, std::uint8_t* destination, const std::uint8_t* palette, std::uint32_t pixelCount)
{
    bool transparent = false;
    for (std::uint32_t index = 0; index < pixelCount; ++index)
    {
        const std::uint8_t paletteIndex = source[index];
        std::uint16_t output = 0;
        if (paletteIndex == TRANSPARENT_INDEX)
        {
            transparent = true;
        }
        else
        {
            const std::size_t offset = static_cast<std::size_t>(paletteIndex) * 4;
            const std::uint16_t red = static_cast<std::uint16_t>(palette[offset + 2] >> 3);
            const std::uint16_t green = static_cast<std::uint16_t>(palette[offset + 1] >> 3);
            const std::uint16_t blue = static_cast<std::uint16_t>(palette[offset] >> 3);
            output = static_cast<std::uint16_t>(
                0x8000u |
                (static_cast<std::uint32_t>(red) << 10) |
                (static_cast<std::uint32_t>(green) << 5) |
                static_cast<std::uint32_t>(blue));
        }
        write16(destination + static_cast<std::size_t>(index) * 2, output);
    }
    return transparent;
}

}

ShapeConversion convertGlideShape(
    std::uint8_t* destination,
    const std::uint8_t* source,
    const std::uint8_t* palette,
    bool paletteMode)
{
    if (destination == nullptr || source == nullptr)
    {
        return {};
    }

    const std::uint8_t type = source[0];
    const std::uint32_t width = read16(source + 4);
    const std::uint32_t height = read16(source + 6);
    const std::uint32_t pixelCount = width * height;

    write16(destination + 4, static_cast<std::uint16_t>(width));
    write16(destination + 6, static_cast<std::uint16_t>(height));

    const std::uint8_t* sourcePixels = source + SHAPE_HEADER_SIZE;
    std::uint8_t* destinationPixels = destination + SHAPE_HEADER_SIZE;

    bool transparent = false;
    if (type == 0x7Bu)
    {
        if (paletteMode)
        {
            transparent = convert8BitIndices(sourcePixels, destinationPixels, pixelCount);
        }
        else if (palette != nullptr)
        {
            transparent = convert8BitPalette(sourcePixels, destinationPixels, palette, pixelCount);
        }
    }
    else if (type == 0x7Du)
    {
        transparent = convert32Bit(sourcePixels, destinationPixels, pixelCount);
    }
    else
    {
        transparent = convert16Bit(sourcePixels, destinationPixels, pixelCount);
    }

    return ShapeConversion{width, height, transparent};
}

}

extern "C" {

std::int32_t convertGlideShape_wrap(
    void* destination,
    void* source,
    void* palette,
    void* transparent,
    std::int32_t paletteMode)
{
    auto* destinationBytes = static_cast<std::uint8_t*>(destination);
    const auto* sourceBytes = static_cast<const std::uint8_t*>(source);
    const auto* paletteBytes = static_cast<const std::uint8_t*>(palette);
    auto* transparentFlag = static_cast<std::int32_t*>(transparent);

    if (transparentFlag != nullptr)
    {
        *transparentFlag = 0;
    }
    if (destinationBytes == nullptr || sourceBytes == nullptr || transparentFlag == nullptr)
    {
        return 0;
    }

    const nfs::game::ShapeConversion result = nfs::game::convertGlideShape(
        destinationBytes,
        sourceBytes,
        paletteBytes,
        paletteMode != 0);
    *transparentFlag = result.transparent ? 1 : 0;
    return 0;
}

}
