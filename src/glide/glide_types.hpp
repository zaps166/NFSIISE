#pragma once

#include <cstddef>
#include <cstdint>

namespace nfs::glide {

/* Glide ABI types. Everything that the guest can see keeps fixed 32-bit
 * fields; the game stores guest addresses in the pointer members. */

using GrColor = std::uint32_t;
using GrAlpha = std::uint8_t;
using GrFog = std::uint8_t;

constexpr std::int32_t GR_FOG_TABLE_SIZE = 64;
constexpr std::int32_t GR_MAX_TMU = 2;

/* GrVertex is built by the game as 15 floats; the layout is part of the ABI. */
struct GrTmuVertex
{
    float sow;
    float tow;
    float oow;
};
static_assert(sizeof(GrTmuVertex) == 12);

struct GrVertex
{
    float x;
    float y;
    float z;
    float r;
    float g;
    float b;
    float ooz;
    float a;
    float oow;
    GrTmuVertex tmuvtx[GR_MAX_TMU];
};
static_assert(sizeof(GrVertex) == 60);
static_assert(offsetof(GrVertex, r) == 0x0C);
static_assert(offsetof(GrVertex, ooz) == 0x18);
static_assert(offsetof(GrVertex, a) == 0x1C);
static_assert(offsetof(GrVertex, oow) == 0x20);
static_assert(offsetof(GrVertex, tmuvtx) == 0x24);

/* Texture info passed by the guest; `data` is a guest address, not a host
 * pointer, on every build. */
struct GrTexInfo
{
    std::int32_t smallLod;
    std::int32_t largeLod;
    std::int32_t aspectRatio;
    std::int32_t format;
    std::uint32_t data;
    std::uint32_t width;
    std::uint32_t height;
};
static_assert(sizeof(GrTexInfo) == 28);
static_assert(offsetof(GrTexInfo, width) == 0x14);
static_assert(offsetof(GrTexInfo, height) == 0x18);

/* The wrapper keeps texture memory in host RAM instead of emulating the
 * original 2 MiB Voodoo texture heap. Native, non-resampled shapes need more
 * room for the largest HUD and track textures. */
constexpr std::uint32_t TEXTURE_MEMORY_SIZE = 0x800000;
constexpr std::uint32_t MAX_TEXTURE_DIMENSION = 2048;

constexpr std::int32_t GR_FOG_DISABLE = 0x0;
constexpr std::int32_t GR_FOG_WITH_TABLE = 0x2;

constexpr std::int32_t GR_BLEND_ONE = 0x4;
constexpr std::int32_t GR_BLEND_ONE_MINUS_SRC_ALPHA = 0x5;

constexpr std::int32_t GR_COMBINE_OTHER_TEXTURE = 0x1;

constexpr std::int32_t GR_TEXFMT_8BIT = 0x0;
constexpr std::int32_t GR_TEXFMT_YIQ_422 = 0x1;
constexpr std::int32_t GR_TEXFMT_ALPHA_8 = 0x2;
constexpr std::int32_t GR_TEXFMT_INTENSITY_8 = 0x3;
constexpr std::int32_t GR_TEXFMT_ALPHA_INTENSITY_44 = 0x4;
constexpr std::int32_t GR_TEXFMT_P_8 = 0x5;
constexpr std::int32_t GR_TEXFMT_16BIT = 0x8;
constexpr std::int32_t GR_TEXFMT_RGB_565 = 0xA;
constexpr std::int32_t GR_TEXFMT_ARGB_1555 = 0xB;
constexpr std::int32_t GR_TEXFMT_ARGB_4444 = 0xC;
constexpr std::int32_t GR_TEXFMT_ALPHA_INTENSITY_88 = 0xD;
constexpr std::int32_t GR_TEXFMT_AP_88 = 0xE;

constexpr std::int32_t GR_TEXTABLE_PALETTE = 0x2;

}
